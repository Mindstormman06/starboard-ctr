#pragma once

#include "ctr_single_screen_layout.h"

#include <span>

// The in-game settings menu as the window uses it (state machine in
// oot3d_native_settings_menu.h): the rows of this port's switches, their
// configured values, the files, the game's own fonts for its text and the
// drawing. Everything here runs on the thread that runs the frame loop; the
// file writes go to a thread of their own.

#include "oot3d_native_settings_menu.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Oot3dNativeGame::SettingsMenuRuntime {

// Once, before the first ImGui frame: rows and their configured values, and
// the game's fonts from its RomFS (the menu falls back to ImGui's font when
// they cannot be read).
void Init(const std::filesystem::path& romfsImage, uint64_t romfsOffset, uint64_t romfsSize);

// The frame loop's host frame number, before the input poll: it drives the
// scripted test (TRIAEVUM_SETTINGS_MENU_SCRIPT on the desktop,
// config/settings_menu_script on the console: "frame:action,..." with the
// actions open, close, up, down, a, b).
void BeginHostFrame(uint64_t hostFrame);
// One sample of the controller per host frame (the input poll). True while
// the menu is open: the game then gets neutral input.
bool Sample(SettingsMenu::Buttons buttons);
[[nodiscard]] bool IsOpen();
[[nodiscard]] bool HoldsInput();
// The game stands still while the menu is open (the owner's request of
// 2026-12-01): the frame loop runs no game refresh and shows the last picture
// again. On unless config/menu_pause (desktop TRIAEVUM_MENU_PAUSE) starts
// with 0. The state of the last sample: the frame loop asks before its poll.
[[nodiscard]] bool HoldsGame();

// Draws the menu (and the GPU time line) into ImGui's foreground list.
void Draw(uint32_t width, uint32_t height);

// Button hints (CtrSingleScreenButtonHints) over the presented picture
// (presentedWidth: its width in upper-screen pixels, 400 times the
// widescreen factor). Row "Button hints" (config/button_hints, on); not while
// the menu is open. strength (0 to 1) scales their opacity: they fade with
// the pieces they belong to.
void DrawButtonHints(uint32_t width, uint32_t height, float presentedWidth, std::span<const CtrButtonHint> hints,
                     float strength = 1.0F);

// The buttons behind the hints that are held now, one bit per
// CtrButtonHintKind (1 << kind). A held button's hint is drawn pressed (light
// face, dark symbol, a little smaller) and comes back over 0.2 s after the
// release (owner, 2026-12-02: the hints should show when they act). Config
// row "Button hints" covers it.
void NoteButtonHintButtons(uint32_t heldKinds);

// Overlay switches (rows "Show pictures per second", "Show GPU time").
[[nodiscard]] bool FpsCounterOn();
[[nodiscard]] bool GpuTimeOn();
// gpu_ms_step of the last perf window (deko3d/OpenGL timer), for the GPU line.
void SetGpuMsStep(double milliseconds);
[[nodiscard]] double GpuMsStep();

// "name=value" for each change since the last call (the frame loop writes
// them to logs/perf.txt as "menu host_frames=N name=value").
[[nodiscard]] std::vector<std::string> TakeLogLines();

} // namespace Oot3dNativeGame::SettingsMenuRuntime
