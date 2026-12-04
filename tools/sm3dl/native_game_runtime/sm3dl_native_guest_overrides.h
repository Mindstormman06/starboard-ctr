#pragma once

// Substituições nativas escritas à mão para funções guest quentes
// ("decompilação parcial").
//
// Contrato: cada GuestOverrides::Override_XXXXXXXX tem a mesma ABI da
// função traduzida Execute_<nome>_XXXXXXXX (frame, context, state) e só é
// chamada pelo prólogo que apply_guest_overrides.py insere na função gerada,
// quando a entrada é a própria entrada da função. Ela devolve:
//   - false: recusou ANTES de qualquer efeito colateral (orçamento de blocos
//     insuficiente, gancho de bloco dentro da função, FPSCR fora do modo
//     padrão, acesso que não cairia no caminho rápido da memória...). A
//     função traduzida roda então inteira, inalterada;
//   - true: executou e deixou registradores, flags (com as mesmas máscaras de
//     liveness do código gerado), VFP, FPSCR, memória, gerações de escrita,
//     BlocksRemaining/BlocksConsumed e o Sm3dlWholeAotFlow exatamente como a
//     versão traduzida deixaria.
//
// Substituições de bloco (Override_<BLOCO> com resumePc): chamadas pelo
// prólogo inserido logo depois do rótulo block_<BLOCO> da função traduzida
// que contém o bloco, antes de o bloco entrar (orçamento, gancho). Devolvem
// false (recusa sem efeito: o bloco traduzido roda) ou true com resumePc = o
// PC de um bloco da mesma função onde a tradução continua (goto), deixando o
// estado exatamente como a tradução deixaria ao entrar nesse bloco; com
// resumePc = 0 a função traduzida devolve `flow` (saída por limite etc.).
// A equivalência é verificada por run_guest_override_equivalence.py contra o
// C++ gerado; uma substituição só entra em guest_overrides.json depois de
// passar sem nenhuma diferença.

#include "sm3dl_native_whole_aot_runtime.h"
#include "sm3dl_aot_architectural_state.h"

#include <cstddef>
#include <cstdint>

namespace Sm3dlNativeGame {

// Liga/desliga em tempo de execução (padrão: ligado). Desligado, o prólogo
// gerado cai direto na tradução, o que permite A/B no console sem recompilar.
extern bool gSm3dlGuestOverridesEnabled;

inline bool Sm3dlGuestOverridesEnabled() noexcept {
    return gSm3dlGuestOverridesEnabled;
}

void SetSm3dlGuestOverridesEnabled(bool enabled) noexcept;

// Perfil guest (sm3dl_native_guest_profile.cpp). Nos quadros medidos o
// callback de entrada de bloco é o do perfil, chamado em todos os blocos, mas
// ele só repassa ao callback original os PCs do filtro original. Sem este
// registro as substituições viam "gancho em todos os blocos" e recusavam em
// todo quadro medido (e as de bloco no topo de laço recusavam a cada volta),
// então o perfil media a tradução, nunca a versão nativa. Com ele, uma
// substituição só recusa se o perfil repassaria algum PC do seu intervalo;
// senão ela roda e marca no perfil a própria entrada (o tempo nativo fica no
// bloco de entrada). Preenchido pelo perfil; vazio, nada muda.
struct Sm3dlGuestOverrideProfileHook {
    // Callback que o perfil instala (GuestBlockProfiler::OnBlockEntry).
    sm3dl::recomp::a32::BlockEntryCallback Callback = nullptr;
    // O perfil repassaria ao callback original algum PC em [first, last]?
    bool (*Forwards)(const void* user, uint32_t first, uint32_t last) noexcept = nullptr;
    // Conta uma entrada em `pc` e passa a atribuir o tempo a ele.
    void (*Mark)(void* user, uint32_t pc) noexcept = nullptr;
};

extern Sm3dlGuestOverrideProfileHook gSm3dlGuestOverrideProfileHook;

struct Sm3dlGuestOverrideInfo {
    uint32_t Entry = 0;
    const char* Name = "";
    uint64_t Calls = 0;     // vezes em que a versão nativa executou
    uint64_t Declined = 0;  // vezes em que recusou e a tradução executou
};

// Tabela estática das substituições compiladas, com contadores.
size_t Sm3dlGuestOverrideCount() noexcept;
const Sm3dlGuestOverrideInfo* Sm3dlGuestOverrideTable() noexcept;

namespace GuestOverrides {

#define SM3DL_GUEST_OVERRIDE_DECLARE(entry)                                   \
    bool Override_##entry(Sm3dlWholeAotFrame& frame,                          \
                          Sm3dlWholeAotContext& context,                      \
                          Sm3dlAotArchitecturalState& state,                  \
                          Sm3dlWholeAotFlow& flow) noexcept;

SM3DL_GUEST_OVERRIDE_DECLARE(00372070) // sm3dl_translate_mtx3x4_local
SM3DL_GUEST_OVERRIDE_DECLARE(002CDE90)
SM3DL_GUEST_OVERRIDE_DECLARE(003094CC)
SM3DL_GUEST_OVERRIDE_DECLARE(002F9430) // PauseRenderBuffer_SetVec2Range
SM3DL_GUEST_OVERRIDE_DECLARE(0036E168) // Math_SmoothStepToF (nome do inventário)
SM3DL_GUEST_OVERRIDE_DECLARE(003325F0) // Math3D_CylOutsideCylDist
SM3DL_GUEST_OVERRIDE_DECLARE(00307C94) // PicaCommandWriter_UploadVertexFloatUniforms
SM3DL_GUEST_OVERRIDE_DECLARE(003727F0) // Math_SinF
SM3DL_GUEST_OVERRIDE_DECLARE(004A022C) // efeito de áudio: atraso de 4 canais
SM3DL_GUEST_OVERRIDE_DECLARE(004A0338) // efeito de áudio: reverberação estéreo
SM3DL_GUEST_OVERRIDE_DECLARE(00371738) // Runtime_Memcpy
SM3DL_GUEST_OVERRIDE_DECLARE(0047AF24) // busca em 50 entradas
SM3DL_GUEST_OVERRIDE_DECLARE(00307B50) // PicaTev_ConvertSource
SM3DL_GUEST_OVERRIDE_DECLARE(00307DC8) // PicaCompare_ConvertFunction
SM3DL_GUEST_OVERRIDE_DECLARE(002BBB14) // Math3D_CirSquareVsTriSquare
SM3DL_GUEST_OVERRIDE_DECLARE(002DCEF4) // Mtx3x3_Multiply

#define SM3DL_GUEST_BLOCK_OVERRIDE_DECLARE(entry)                             \
    bool Override_##entry(Sm3dlWholeAotFrame& frame,                          \
                          Sm3dlWholeAotContext& context,                      \
                          Sm3dlAotArchitecturalState& state,                  \
                          Sm3dlWholeAotFlow& flow,                            \
                          uint32_t& resumePc) noexcept;

SM3DL_GUEST_BLOCK_OVERRIDE_DECLARE(00466E68) // MeshCommandPacket_Submit: cópia
SM3DL_GUEST_BLOCK_OVERRIDE_DECLARE(003247B0) // BgCheck_LineTestImpl: zera marcas
SM3DL_GUEST_BLOCK_OVERRIDE_DECLARE(002FA674) // CalculateGyroscopeAxisStatus: média
SM3DL_GUEST_BLOCK_OVERRIDE_DECLARE(00308920) // NativeCurve_SampleFloat: busca
SM3DL_GUEST_BLOCK_OVERRIDE_DECLARE(00308604) // CsabCurve_SampleRotation: busca
SM3DL_GUEST_BLOCK_OVERRIDE_DECLARE(00303C78) // FUN_00303b24: cópia de 64 bytes
SM3DL_GUEST_BLOCK_OVERRIDE_DECLARE(0046700C) // MeshCommandPacket_PatchBoneUniforms: cópia
SM3DL_GUEST_BLOCK_OVERRIDE_DECLARE(003563E0) // FUN_003562c0: percurso da lista

#undef SM3DL_GUEST_BLOCK_OVERRIDE_DECLARE
#undef SM3DL_GUEST_OVERRIDE_DECLARE

} // namespace GuestOverrides
} // namespace Sm3dlNativeGame
