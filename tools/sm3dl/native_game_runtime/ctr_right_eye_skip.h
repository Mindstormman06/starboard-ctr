#pragma once

// Super Mario 3D Land draws the upper screen twice in every frame, once per
// eye, also with the 3D slider at 0: its frame function (0x1CF3F8) runs the
// left-eye draw list, sends the picture to the left display, runs the
// right-eye list, sends that to the right display, then the lower screen's
// list, without any condition. This port shows one picture and threw the
// right eye's draws away after the game and the PICA frontend had produced
// them (on the world map 155 of 355 draws).
//
// Each list is an object inside the game's draw director (left +0x110, lower
// +0x250, right +0x394) and its runner (0x221AE4) reads a flags word at
// +0x44 of the list: bit 0 skips the list's functor, bit 1 skips its
// executors. With both bits set on the right-eye list the game itself draws
// nothing for the right eye; the pass's clear and its display transfer still
// happen, so a frame keeps its three transfers.
//
// The director is the object at +0x20 of the game's framework object, which
// is found by its vtable (0x003D6724). The addresses belong to one build of
// the game (the owner's dump): four words of its code are compared first,
// and with any other build nothing is written.
//
// Measured on the laptop (2026-12-02, World 3-2, Linux Vulkan with the
// console's thread arrangement): graphics worker 7.3 -> 2.7 ms per step,
// 13 -> 8.3 requests per frame, the same draws per frame reach the renderer.
// config/skip_right_eye (desktop TRIAEVUM_SKIP_RIGHT_EYE); comparison-cycle
// variant "righteye". Not while the title demo's sway is on: it takes the
// right eye's camera from that pass.

#include <array>
#include <cstdint>

namespace Oot3dNativeGame {

class CtrRightEyeSkip {
  public:
    static constexpr uint32_t kFrameworkVtable = 0x003D6724U;
    // Where the framework object was on the laptop and in the emulator; a
    // scan of the title's memory finds it elsewhere.
    static constexpr uint32_t kUsualFrameworkAddress = 0x15916840U;
    static constexpr uint32_t kDirectorOffset = 0x20U;
    static constexpr uint32_t kLeftListOffset = 0x110U;
    static constexpr uint32_t kLowerListOffset = 0x250U;
    static constexpr uint32_t kRightListOffset = 0x394U;
    static constexpr uint32_t kListFlagsOffset = 0x44U;
    static constexpr uint32_t kSkipBits = 3U;
    static constexpr uint32_t kMaximumScans = 20U;
    static constexpr uint64_t kFramesBetweenScans = 120U;

    // The game's code this was read from: {address, word}.
    static constexpr std::array<std::array<uint32_t, 2>, 5> kSignature{{
        {0x001CF4C0U, 0xE1A00005U}, // mov r0, r5 (the director)
        {0x001CF4C4U, 0xEB014984U}, // bl 0x221ADC (the right-eye list)
        {0x00221AFCU, 0xE3100001U}, // tst r0, #1 (flags bit 0)
        {0x00221B20U, 0xE5950044U}, // ldr r0, [r5, #0x44] (the flags)
        {0x00221B24U, 0xE1B00F00U}, // lsls r0, r0, #30 (flags bit 1)
    }};

    struct Stats {
        bool SignatureChecked = false;
        bool SignatureMatches = false;
        uint32_t Framework = 0;
        uint32_t Director = 0;
        uint32_t Scans = 0;
        uint64_t Writes = 0;
        bool Skipping = false;
    };

    template <typename Memory>
    [[nodiscard]] static bool ReadValidatedLists(
        Memory& memory, uint32_t framework, uint32_t& director,
        uint32_t& left, uint32_t& lower, uint32_t& right) {
        if (!memory.Read32(framework + kDirectorOffset, &director) ||
            director < 0x08000000U || director >= 0x18000000U ||
            (director & 3U) != 0U) {
            return false;
        }
        if (!memory.Read32(director + kLeftListOffset + kListFlagsOffset, &left) ||
            !memory.Read32(director + kLowerListOffset + kListFlagsOffset, &lower) ||
            !memory.Read32(director + kRightListOffset + kListFlagsOffset, &right)) {
            return false;
        }
        // The lists as they were read: the two that must draw have neither
        // bit, and no list has a bit this code does not know.
        if ((left & kSkipBits) != 0U || (lower & kSkipBits) != 0U ||
            left > 0xFFU || lower > 0xFFU || right > 0xFFU) {
            return false;
        }
        return true;
    }

    template <typename Memory>
    [[nodiscard]] static bool LooksLikeFramework(
        Memory& memory, uint32_t framework) {
        uint32_t vtable = 0U;
        if (framework == 0U || (framework & 3U) != 0U ||
            !memory.Read32(framework, &vtable) || vtable != kFrameworkVtable) {
            return false;
        }
        uint32_t director = 0U;
        uint32_t left = 0U;
        uint32_t lower = 0U;
        uint32_t right = 0U;
        return ReadValidatedLists(memory, framework, director, left, lower, right);
    }

    // Call after guest memory is replaced (savestate load): a restored image
    // may hold skip bits written before the save even if skip is now off, and
    // frame numbers may jump backwards.
    void NoteStateRestored() noexcept {
        mStats.SignatureChecked = false;
        mStats.SignatureMatches = false;
        mStats.Framework = 0U;
        mStats.Director = 0U;
        mStats.Scans = 0U;
        mStats.Skipping = false;
        mNextScanFrame = 0U;
        mLastFrame = 0U;
        mNeedsUndoCheck = true;
    }

    // Once per game refresh, on the game thread. `skip`: the right-eye list
    // should be off now. `scan(word)` returns the address of a word of the
    // title's memory with that value, or 0.
    template <typename Memory, typename Scan>
    void Update(Memory& memory, uint64_t frame, bool skip, Scan&& scan) {
        if (frame < mLastFrame) {
            NoteStateRestored();
        }
        mLastFrame = frame;
        if (!mStats.SignatureChecked) {
            mStats.SignatureChecked = true;
            mStats.SignatureMatches = true;
            for (const auto& [address, expected] : kSignature) {
                uint32_t word = 0;
                if (!memory.Read32(address, &word) || word != expected) mStats.SignatureMatches = false;
            }
        }
        mStats.Skipping = false;
        if (!mStats.SignatureMatches) return;
        // Nothing to undo and nothing asked: the object is not looked for.
        if (!skip && mStats.Writes == 0U && !mNeedsUndoCheck) return;
        uint32_t word = 0;
        if (mStats.Framework == 0U || !memory.Read32(mStats.Framework, &word) || word != kFrameworkVtable) {
            mStats.Framework = 0U;
            if (LooksLikeFramework(memory, kUsualFrameworkAddress)) {
                mStats.Framework = kUsualFrameworkAddress;
            } else if (mStats.Scans < kMaximumScans && frame >= mNextScanFrame) {
                ++mStats.Scans;
                mNextScanFrame = frame + kFramesBetweenScans;
                mStats.Framework = scan(kFrameworkVtable);
            }
            if (mStats.Framework == 0U) return;
        }
        uint32_t director = 0;
        uint32_t left = 0;
        uint32_t lower = 0;
        uint32_t right = 0;
        if (!ReadValidatedLists(memory, mStats.Framework, director, left, lower, right)) {
            mStats.Framework = 0U;
            mStats.Director = 0U;
            return;
        }
        mStats.Director = director;
        const uint32_t wanted = (right & ~kSkipBits) | (skip ? kSkipBits : 0U);
        if (right != wanted) {
            if (!memory.Write32(director + kRightListOffset + kListFlagsOffset, wanted)) return;
            ++mStats.Writes;
        }
        if (!skip) {
            mNeedsUndoCheck = false;
        }
        mStats.Skipping = skip;
    }

    [[nodiscard]] const Stats& GetStats() const noexcept { return mStats; }

  private:
    Stats mStats;
    uint64_t mNextScanFrame = 0;
    uint64_t mLastFrame = 0;
    bool mNeedsUndoCheck = false;
};

} // namespace Oot3dNativeGame
