#include "oot3d_native_pica_gx_worker.h"

#include "oot3d_native_guest_memory_exclusive.h"
#include "oot3d_switch_threads.h"

#include <chrono>
#include <exception>
#include <utility>

namespace Oot3dNativeGame {

namespace {

uint64_t NanosecondsSince(std::chrono::steady_clock::time_point start) {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - start)
            .count());
}

} // namespace

NativePicaGxWorker::NativePicaGxWorker(Oot3dNativePicaFrontend& frontend)
    : mFrontend(frontend) {
    // The game thread waits for this worker before it changes guest memory's
    // tables (oot3d_native_guest_memory_exclusive.h).
    SetGuestMemoryTableChangeHook(
        [](void* user) { static_cast<NativePicaGxWorker*>(user)->WaitIdle(); },
        this);
}

NativePicaGxWorker::~NativePicaGxWorker() {
    SetGuestMemoryTableChangeHook(nullptr, nullptr);
    {
        std::lock_guard lock(mMutex);
        mStop = true;
    }
    mWork.notify_all();
    if (mThread.joinable()) {
        mThread.join();
    }
}

void NativePicaGxWorker::Submit(NativePicaGxJob job) {
    {
        std::lock_guard lock(mMutex);
        if (!mThread.joinable()) {
            mThread = std::thread([this] { Loop(); });
            mThreadId = mThread.get_id();
        }
        mPending.fetch_add(1U, std::memory_order_release);
        mJobs.push_back(std::move(job));
    }
    mWork.notify_one();
}

void NativePicaGxWorker::WaitIdle() {
    if (mPending.load(std::memory_order_acquire) == 0U) {
        return;
    }
    // The worker itself never waits for itself (a guest-memory hook reached
    // from the frontend would otherwise never return).
    if (std::this_thread::get_id() == mThreadId) {
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    std::unique_lock lock(mMutex);
    mIdle.wait(lock, [this] {
        return mPending.load(std::memory_order_acquire) == 0U;
    });
    ++mStats.Waits;
    mStats.WaitNanoseconds += NanosecondsSince(start);
}

void NativePicaGxWorker::TakeFinished(
    std::vector<NativePicaGxFinishedJob>& out) {
    std::lock_guard lock(mMutex);
    for (auto& finished : mFinished) {
        out.push_back(std::move(finished));
    }
    mFinished.clear();
    mFinishedPending.store(false, std::memory_order_release);
}

NativePicaGxWorkerStats NativePicaGxWorker::Stats() const {
    std::lock_guard lock(mMutex);
    NativePicaGxWorkerStats stats = mStats;
    stats.Holds = mHolds.load(std::memory_order_relaxed);
    stats.HoldRefreshes = mHeldRefreshes.load(std::memory_order_relaxed);
    stats.EarlyReleases = mEarlyReleases.load(std::memory_order_relaxed);
    return stats;
}

void NativePicaGxWorker::Loop() {
    PlaceSwitchThread(SwitchThreadRole::PicaFrontend);
    std::unique_lock lock(mMutex);
    for (;;) {
        mWork.wait(lock, [this] { return mStop || !mJobs.empty(); });
        if (mJobs.empty()) {
            return;  // stopping, nothing queued
        }
        NativePicaGxJob job = std::move(mJobs.front());
        mJobs.pop_front();
        lock.unlock();

        const auto start = std::chrono::steady_clock::now();
        NativePicaGxFinishedJob finished;
        finished.Packet = job.Packet;
        finished.CpuFillDone = job.CpuFillDone;
        if (job.CompositionDomain.has_value()) {
            mFrontend.SetCommandListCompositionDomain(*job.CompositionDomain);
        }
        // An exception out of the frontend or the sink becomes a failed
        // request: the game thread reports it where it would have been
        // thrown without the worker (DeliverFinishedPicaJobs), instead of
        // the process ending on this thread.
        try {
            std::string compositionError;
            if (job.HasCompositionSpans &&
                !mFrontend.SetNextCommandListCompositionSpans(
                    job.Packet.Parameters[0], job.Packet.Parameters[1],
                    job.CompositionSpans, &compositionError)) {
                finished.Submitted = false;
                finished.Error = compositionError;
            } else {
                finished.Submitted = mFrontend.SubmitGspCommand(
                    job.Packet, job.CommandList, &finished.Error,
                    &finished.Result.DisplayTransferDeferredToGpu,
                    &finished.Result.MemoryFillDeferredToGpu,
                    &finished.Result.DisplayTransferCpuCopySuppressed);
            }
            for (const auto interrupt : mFrontend.TakePendingInterrupts()) {
                finished.Interrupts.push_back(static_cast<uint8_t>(interrupt));
            }
        } catch (const std::exception& exception) {
            finished.Submitted = false;
            finished.Error = exception.what();
        }
        const uint64_t nanoseconds = NanosecondsSince(start);
        const bool commandList =
            (job.Packet.Control & 0xFFU) ==
            static_cast<uint32_t>(Oot3dGspCommandId::SubmitCommandList);

        lock.lock();
        mFinished.push_back(std::move(finished));
        mFinishedPending.store(true, std::memory_order_release);
        ++mStats.Jobs;
        mStats.CommandLists += commandList ? 1U : 0U;
        mStats.WorkNanoseconds += nanoseconds;
        mAttention.store(true, std::memory_order_release);
        if (mPending.fetch_sub(1U, std::memory_order_acq_rel) == 1U) {
            mIdle.notify_all();
        }
    }
}

} // namespace Oot3dNativeGame
