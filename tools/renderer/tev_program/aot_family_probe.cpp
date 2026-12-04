// Developer-only whole-family experiment. Generated title code remains private.
#define SM3DL_GEOMETRY_KERNEL_TEST
#include "sm3dl_cpu_geometry_kernel_probe.cpp"
#include <atomic>

namespace {
uint64_t familyHits=0;
Sm3dlWholeAotFlow FamilyTriangle(Sm3dlWholeAotFrame& frame,Sm3dlWholeAotContext& context,
    Sm3dlAotArchitecturalState& state,uint32_t pc) {
    state.Flush(0x7FFFU,true);
    const auto returnPc=frame.Guest.r[14];
    a32::ExecutionResult result{};Sm3dlWholeAotStats stats{};uint32_t used=0;
    bool ok=Triangle(pc,frame.Guest,context.Memory,&result,&stats,context.ExternalCall,
        context.BlocksRemaining,&used,nullptr,nullptr,nullptr,0,nullptr,true,returnPc);
    state.Reload(0x7FFFU,true);
    context.BlocksRemaining-=used;
    context.Stats.MemoryFaults+=stats.MemoryFaults;
    context.Stats.BlockLimitExits+=stats.BlockLimitExits;
    if (!ok) return Sm3dlAotBlockLimit(context,pc);
    switch(result.kind) {
    case a32::ExitKind::Branch: return result.pc==returnPc?Sm3dlAotReturned(result.pc):Sm3dlAotBranch(result.pc);
    case a32::ExitKind::MemoryFault: return {Sm3dlWholeAotFlowKind::MemoryFault,result.pc,result.detail};
    case a32::ExitKind::BlockLimit: return {Sm3dlWholeAotFlowKind::BlockLimit,result.pc,0};
    default: return {Sm3dlWholeAotFlowKind::Unsupported,result.pc,result.detail};
    }
}
#include "family_generated.inc"

bool FamilyExecute(uint32_t pc,a32::GuestState& guest,NativeA32Memory& memory,
    a32::ExecutionResult* result,Sm3dlWholeAotStats* stats,
    Sm3dlWholeAotExternalCall external,uint32_t budget,uint32_t* consumed,
    a32::BlockEntryCallback callback,void* user,const uint32_t* pcs,size_t count,
    const Sm3dlAotBlockEntryFilter* filter,bool skipFirst,uint32_t stop) {
    if (!FamilySupportsRoot(pc) || stop!=guest.r[14] || !result || !stats || !budget ||
        FamilyObserved(pc,&stop,1) ||
        (callback && (!count || FamilyObserved(pc,pcs,count))))
        return original->Execute(pc,guest,memory,result,stats,external,budget,consumed,
            callback,user,pcs,count,filter,skipFirst,stop);
    Sm3dlWholeAotFrame frame(guest);Sm3dlAotArchitecturalState state(guest);
    Sm3dlWholeAotContext context{memory,memory,*stats,external,
        kFamilyOptimized?nullptr:callback,user,pcs,count,filter,skipFirst,budget};
    Sm3dlWholeAotFlow flow;
    try {
        Sm3dlWholeAotExecutionScope scope;
        flow=RunFamily(frame,context,state,pc);
    } catch(const Sm3dlWholeAotObservableExit& exit) {
        state.Flush(0x7FFFU,true);
        Sm3dlWholeAotTakeObservableExitSnapshot(exit.Pc,&guest);
        state.Reload(0x7FFFU,true);
        flow=Sm3dlAotBranch(exit.Pc);
    }
    state.Flush(0x7FFFU,true);guest.r[15]=flow.Pc;
    ++familyHits;++stats->Calls;
    if(consumed) *consumed=context.BlocksConsumed()?context.BlocksConsumed():1;
    switch(flow.Kind) {
    case Sm3dlWholeAotFlowKind::Returned:
    case Sm3dlWholeAotFlowKind::Branch:
        *result={a32::ExitKind::Branch,flow.Pc,a32::FallbackReason::None,0};break;
    case Sm3dlWholeAotFlowKind::MemoryFault:
        *result={a32::ExitKind::MemoryFault,flow.Pc,a32::FallbackReason::None,flow.Detail};break;
    case Sm3dlWholeAotFlowKind::BlockLimit:
        *result={a32::ExitKind::BlockLimit,flow.Pc,a32::FallbackReason::None,context.BlocksConsumed()};break;
    case Sm3dlWholeAotFlowKind::Svc:
        *result={a32::ExitKind::Svc,flow.Pc,a32::FallbackReason::None,flow.Detail};break;
    default:
        ++stats->UnsupportedExits;
        *result={a32::ExitKind::Unsupported,flow.Pc,a32::FallbackReason::Unsupported,flow.Detail};break;
    }
    return true;
}
}
extern "C" __declspec(dllexport) uint64_t sm3dl_invocation_candidate_hits() noexcept { return familyHits; }
extern "C" __declspec(dllexport) bool sm3dl_family_eligible(
    uint32_t pc,const a32::GuestState* state,bool hasCallback,
    const uint32_t* pcs,size_t count) noexcept {
    return state && FamilySupportsRoot(pc) && !FamilyObserved(pc,&state->r[14],1) &&
        (!hasCallback || (count && !FamilyObserved(pc,pcs,count)));
}
extern "C" __declspec(dllexport) uint64_t sm3dl_invocation_native_leaf_hits() noexcept { return acceptedInvocations; }
extern "C" __declspec(dllexport) uint32_t sm3dl_invocation_coverage_entry(uint32_t index) noexcept {
    return index<std::size(kFamilyEntries)?kFamilyEntries[index]:0;
}
extern "C" __declspec(dllexport) uint64_t sm3dl_invocation_coverage_hits(uint32_t index) noexcept {
    return index<std::size(familyVisits)?familyVisits[index]:0;
}
extern "C" __declspec(dllexport) const Sm3dlWholeAotProgramV2*
sm3dl_title_whole_aot_query(uint32_t abi) noexcept {
    if(abi!=kSm3dlWholeAotPluginAbiV2) return nullptr;
    static Sm3dlWholeAotProgramV2 program{};
    if(!program.Execute) {
        auto path=std::getenv("SM3DL_FAMILY_ORACLE");
        if(!path) path=std::getenv("SM3DL_INVOCATION_BASELINE");
        if(!path)return nullptr;
        auto module=LoadLibraryExA(path,nullptr,LOAD_WITH_ALTERED_SEARCH_PATH);if(!module)return nullptr;
        HMODULE self=nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(FamilyExecute),&self);
        if(module==self) return nullptr; // A control module needs a separate frozen oracle.
        using Query=const Sm3dlWholeAotProgramV2* (*)(uint32_t) noexcept;
        auto query=reinterpret_cast<Query>(GetProcAddress(module,"sm3dl_title_whole_aot_query"));
        original=query?query(abi):nullptr;if(!original || original->StructSize!=sizeof(program))return nullptr;
        program=*original;program.Execute=FamilyExecute;
    }
    return &program;
}
