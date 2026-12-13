# Licenses and Third-Party Notices

This port is licensed under GPL-3.0-or-later (full text in [`LICENSES/GPL-3.0.txt`](GPL-3.0.txt)).
This codebase originated from [TriAevum](https://github.com/coccofresco/TriAevum), by [coccofresco](https://github.com/coccofresco) and [Gustavo Henrique Rocha](https://github.com/GustavoHenriqueRocha).

All license texts and upstream notices are consolidated in this `LICENSES/` directory
(`LICENSE_SCOPE.md` and `THIRD_PARTY_NOTICES.md` were merged below, and the GPL-3.0
text was moved from the repository root to `LICENSES/GPL-3.0.txt`).

Note: `runtime/three_ds_recomp/src/fast/immerse/` (MXAO by Pascal Gilcher, whose
upstream permission applied exclusively to TriAevum) and the upstream Ocarina of
Time 3D title-specific modules have been removed from this fork.

---

# What the Switch build contains

The Switch program a port ships (for example `sm3dl.nro`) is this repository's
runtime linked with the libraries below. A release that distributes it must
include `LICENSES/GPL-3.0.txt`, this file and every file named here.

| Component | License | Text |
| --- | --- | --- |
| [This runtime (TriAevum descendant)](https://github.com/coccofresco/TriAevum) | GPL-3.0-or-later | `LICENSES/GPL-3.0.txt` |
| [Azahar](https://github.com/azahar-emu/azahar) PICA and audio subsets | GPL-2.0-or-later | `tools/sm3dl/third_party/azahar_audio/LICENSE.txt` |
| [nihstro](https://github.com/neobrain/nihstro) subset | BSD-3-Clause | `tools/sm3dl/third_party/azahar_pica/NIHSTRO_LICENSE.txt` |
| [libultraship](https://github.com/Kenix3/libultraship) | MIT | `runtime/three_ds_recomp/LICENSE` |
| Dear ImGui | MIT | `LICENSES/third_party/imgui-LICENSE.txt` |
| nlohmann/json | MIT | `LICENSES/nlohmann-json-MIT.txt` |
| spdlog | MIT | `LICENSES/third_party/spdlog-LICENSE` |
| fmt (bundled in spdlog) | MIT | `LICENSES/third_party/fmt-LICENSE.rst` |
| tinyxml2 | zlib | `LICENSES/third_party/tinyxml2-LICENSE.txt` |
| libzip | BSD-3-Clause | `LICENSES/third_party/libzip-LICENSE` |
| Zstandard | BSD-3-Clause | `LICENSES/zstd-BSD-3-Clause.txt` |
| Monocypher | BSD-2-Clause or CC0 | `LICENSES/third_party/monocypher-LICENCE.md` |
| [prism](https://github.com/KiritoDv/prism-processor) | MIT | `LICENSES/third_party/prism-LICENSE` |
| thread-pool | MIT | `LICENSES/third_party/threadpool-LICENSE.txt` |
| stb_image | MIT or public domain | `LICENSES/third_party/stb-LICENSE.txt` |
| SDL2 | zlib | `LICENSES/SDL2-zlib.txt` |
| zlib | zlib | `LICENSES/third_party/zlib-LICENSE` |
| [UAM](https://github.com/devkitPro/uam) (deko3d's shader compiler, with Mesa code) | zlib and Mesa's MIT license | `LICENSES/third_party/uam-LICENSE` |
| Mesa EGL and glapi ([devkitPro](https://github.com/devkitPro) switch-mesa) | Mesa's MIT license | Mesa's license text in `LICENSES/third_party/uam-LICENSE` |
| [libnx](https://github.com/switchbrew/libnx) | ISC | `LICENSES/third_party/libnx-LICENSE.md` |
| [deko3d](https://github.com/devkitPro/deko3d) | zlib | `LICENSES/third_party/deko3d-LICENSE` |
| libcurl (devkitPro switch-curl, libnx TLS backend) | curl license (MIT/X style) | `LICENSES/third_party/curl-COPYING` |
| libdrm_nouveau (devkitPro switch-libdrm_nouveau) | MIT | `LICENSES/third_party/libdrm_nouveau-NOTICES.txt` |
| glad (OpenGL loader) | MIT; Khronos MIT-style notice for `khrplatform.h` | `LICENSES/third_party/glad-LICENSE`, `LICENSES/third_party/glad-khrplatform-NOTICE.txt` |
| newlib and the GCC runtime libraries (devkitA64) | newlib's BSD-style notices; GPL-3.0 with the GCC Runtime Library Exception | `LICENSES/third_party/newlib-COPYING.NEWLIB`, `LICENSES/third_party/gcc-COPYING.RUNTIME`, `LICENSES/GPL-3.0.txt` |

The devkitPro texts are those of the package versions in the kit image:
libnx 4.12.0, deko3d 0.5.0, switch-curl 7.69.1, switch-libdrm_nouveau 1.0.1,
switch-glad 0.1.27, newlib 4.6.0 and GCC 16.1.0 (devkitA64 r30).

---

# License inventory

This directory is the release-facing index for third-party licenses. Until
dependency vendoring is normalized, authoritative copies also remain beside
their imported source.

| Component | License | Authoritative repository copy |
| --- | --- | --- |
| Original TriAevum contributions | GPL-3.0-or-later | `LICENSES/GPL-3.0.txt` and this file |
| Azahar PICA subset | GPL-2.0-or-later | File headers and `tools/sm3dl/third_party/azahar_audio/LICENSE.txt` |
| Azahar audio subset | GPL-2.0-or-later | `tools/sm3dl/third_party/azahar_audio/LICENSE.txt` |
| nihstro subset | BSD-3-Clause | `tools/sm3dl/third_party/azahar_pica/NIHSTRO_LICENSE.txt` |
| libultraship | MIT | `runtime/three_ds_recomp/LICENSE` |
| NVIDIA NRI | MIT | `LICENSES/NRI-MIT.txt` and pinned upstream source |
| TriAevum DLSS module (separately licensed) | MIT for its integration code; NVIDIA's NGX SDK library linked into it under NVIDIA's terms | `LICENSES/dlss-LICENSE.md` |
| NVIDIA DLSS SDK (NGX library, `nvngx_dlss` runtime) | NVIDIA RTX SDKs licence | `LICENSES/NVIDIA-DLSS-SDK-LICENSE.txt`, copied by the packager from the SDK |
| AMD FidelityFX SDK FSR runtime (`amd_fidelityfx_vk.dll`) | MIT | `LICENSES/FidelityFX-SDK-MIT.txt` |
| Godot Engine contact shadows port | MIT | `LICENSES/Godot-MIT.txt` and the ported file headers |
| SDL2 2.32.10 (statically linked) | zlib | `LICENSES/SDL2-zlib.txt` |
| SDL_GameControllerDB mappings | zlib | `LICENSES/SDL-GameControllerDB-zlib.txt` |
| Zstandard 1.5.6 (statically linked) | BSD-3-Clause (upstream is dual BSD/GPL-2.0; used under BSD) | `LICENSES/zstd-BSD-3-Clause.txt` |
| Microsoft Visual C++ runtime for shaderc | Microsoft runtime redistribution terms | `LICENSES/Microsoft-Visual-Cpp-Runtime.md` |
| NXVK probe | GPL-2.0-or-later | `ports/switch_vulkan_probe/COPYING` |
| shaderc shared runtime | Apache-2.0 | `LICENSES/shaderc-Apache-2.0.txt` |
| CPython 3.13 runtime embedded by Forge | Python Software Foundation License | `LICENSES/Python-3.13.txt` |
| Capstone 5.0.7 embedded by Forge | BSD-style | `LICENSES/Capstone-BSD.txt` |
| PyInstaller 6.16.0 bootloader | GPL-2.0-or-later with bootloader exception | `LICENSES/PyInstaller-GPL-2.0-or-later-with-bootloader-exception.txt` |
| LLVM 22 Forge tools (`llc`, `lld-link`) | Apache-2.0 WITH LLVM-exception | `LICENSES/shaderc-Apache-2.0.txt` plus `LICENSES/LLVM-exception.txt` |

The public packager must include `LICENSES/GPL-3.0.txt` and copy applicable donor
texts into its own `LICENSES` directory. This index does not replace any
license text.

---

# License scope

TriAevum is a mixed-provenance work. This file describes scope; it is not a
license for Nintendo software, third-party mods or any other material whose
copyright is owned by somebody else.

## Repository code

Original TriAevum contributions are licensed under the GNU General Public
License, version 3 or (at your option) any later version
(`GPL-3.0-or-later`). The complete text is in `LICENSES/GPL-3.0.txt`.

Existing component licenses and source-file notices remain in force. Adding a
root license does not relicense donor code. Executable product paths combine
the original contributions with GPL-2.0-or-later Azahar-derived code; that
code's "or later" option permits the combined product to be conveyed under
GPL-3.0-or-later. Permissively licensed components retain their MIT or BSD
notices and permissions.

Attribution is preserved through copyright headers, this file and the
component license texts. These notices must remain with source and
binary distributions as required by their applicable licenses. This is not a
separate restriction on the freedoms granted by the GPL.

## Excluded material

No permission is granted here for:

- Nintendo ROMs, executable code, assets, firmware, keys, trademarks or other
  proprietary material;
- generated or translated title modules and decompiled title source;
- patches, textures or payloads from the TopScreen mod or another mod unless
  their respective author has granted redistribution permission;
- the iMMERSE module (MXAO by Pascal Gilcher), which is not part of this
  repository; see [the exception below](#exception-the-immerse-module);
- the DLSS module, `runtime/three_ds_recomp/src/fast/dlss/`, and NVIDIA's DLSS
  SDK components it is built and distributed with; see
  [the exception below](#exception-the-dlss-module);
- proprietary SDKs, redistributable libraries or model files whose own terms
  do not permit inclusion.

This port distributes no translated title modules, no translated or generated
title source and no program built from a game: the build kit (`kit/`) makes
them on the player's own computer from the player's own dump, and they stay
there. ROMs, extracted assets, keys, unapproved mod payloads and SDKs remain
excluded. Output made locally from a dump is private user data and is not
covered by this repository's licence.

## Exception: the iMMERSE module

The upstream TriAevum project integrated MXAO from Pascal Gilcher's iMMERSE under
the author's explicit permission, granted exclusively to the TriAevum project; the
permission does not pass to recipients, forks or other projects. Its sources
(`runtime/three_ds_recomp/src/fast/immerse/`) were therefore removed from this
fork (commit `85c92772`). What remains is the module interface
`runtime/three_ds_recomp/module_interface/sm3dl/immerse_module.h`, which the
upstream maintainer licensed under MIT, and the runtime's loader for it; no build
of this port contains MXAO. All rights in iMMERSE remain with its author.

## Exception: the DLSS module

The directory `runtime/three_ds_recomp/src/fast/dlss/` is excluded from the
GPL grant above. It is the only part of TriAevum that links NVIDIA's NGX SDK,
and its `LICENSE.md` states the terms and the boundary:

- TriAevum's integration code in it is licensed under the MIT License;
- NVIDIA's NGX SDK library linked into it, and NVIDIA's DLSS runtime
  (`nvngx_dlss.dll`, `libnvidia-ngx-dlss.so.<version>`) distributed beside it,
  remain NVIDIA's, under the NVIDIA RTX SDKs licence that packages reproduce
  as `LICENSES/NVIDIA-DLSS-SDK-LICENSE.txt`. Neither this file nor the GPL
  grants any right in them.

The module is a separate shared library (`triaevum_dlss.dll`,
`libtriaevum_dlss.so`) that links nothing of TriAevum. The GPL runtime links
nothing of NGX and reaches the module only through
`runtime/three_ds_recomp/module_interface/sm3dl/dlss_module.h`, which the
maintainer licenses under MIT so that the module may implement it. The runtime
is complete without the module: building with
`THREE_DS_RECOMP_ENABLE_DLSS_MODULE=OFF`, or leaving the module or NVIDIA's
runtime out, gives every feature except DLSS. The release audit rejects any
other packaged binary that contains NGX code.

## Release review

The technical separation reduces accidental inclusion; it does not determine
whether a particular user's extraction, translation or use is lawful. This
repository holds source code and documentation only: no game files, nothing
made from a game, no keys and no built programs (see the root `README.md` and
`kit/README.md`).

---

# Third-party notices

TriAevum contains or derives from the projects below. This record describes
the current known scope; source-file notices and copied license texts remain
authoritative. Renaming a module never removes its copyright, license or
history.

Community patches and their authors were recorded upstream in TriAevum's
Community Contributions document, including the Linux infrastructure
contribution by [999sian](https://github.com/999sian) in
[PR #6](https://github.com/coccofresco/TriAevum/pull/6). Partial/adapted
integrations retain their original provenance and Git coauthor credit.

## Shipwright / Ship of Harkinian

This repository originated as a fork of
[HarbourMasters/Shipwright](https://github.com/HarbourMasters/Shipwright).
Retained history includes platform integration, resource-system and Fast3D
compatibility work. The N64 game implementation and its extraction toolchain
are not current TriAevum product dependencies. Shipwright also provides the
technical precedent of preparing assets locally from a user-provided game
copy; that precedent is not legal advice or permission for TriAevum content.

The upstream project is commonly named Ship of Harkinian / Shipwright. That is
the donor referred to in project discussions as "Ship of Arkanian."

## Dusklight / Aurora controller architecture

The shared controller identity and routing work references
[TwilitRealm/Dusklight](https://github.com/TwilitRealm/dusklight) at
`97d46baec1c9b1af11b9c9d52314ef1d234911be` (CC0-1.0) and its pinned
[encounter/Aurora](https://github.com/encounter/aurora) at
`7f2801cd0133c9333eadb4e2e6b24100c328d328` (MIT, Luke Street).
Serial normalization in `tools/three_ds/input/three_ds_input.cpp` is adapted
from Aurora's `lib/input.cpp`; the MIT notice is retained in
`LICENSES/Aurora-MIT.txt`. TriAevum keeps its own SDL lifecycle, 3DS mappings
and consolidated ImGui controls rather than importing Aurora's PAD frontend
or Dusklight's game-specific controls.

## libultraship

`runtime/three_ds_recomp` descends from
[Kenix3/libultraship](https://github.com/Kenix3/libultraship), kept in this
repository as ordinary files. libultraship is licensed under the MIT
License, copyright 2022 kenix3. Its upstream license must be included in source
and binary distributions that contain this component.

## Azahar

Selected audio implementation and PICA shader-decompiler behavior comes from
or was adapted against [Azahar Emulator](https://github.com/azahar-emu/azahar).

- `tools/sm3dl/third_party/azahar_pica` imports the GLSL shader decompiler from
  Azahar revision `beb5681ee7f85586501b16b083a961b707092cd7`. Those files are
  GPL-2.0-or-later and retain their headers.
- The same directory imports nihstro definitions under the BSD 3-Clause
  License; its text is in `NIHSTRO_LICENSE.txt`.
- `tools/ctr_services/y2r_service.h` adapts the Y2R fixed-point conversion,
  rotation, tiled output and service contracts from Azahar's
  `src/core/hw/y2r.cpp` and `src/core/hle/service/cam/y2r_u.cpp` at revision
  `beb5681ee7f85586501b16b083a961b707092cd7`, under GPL-2.0-or-later.
  The portable service has its own memory/IPC boundary and regression tests;
  source-file attribution is retained.
- `tools/sm3dl/third_party/azahar_audio` contains an adapted audio subset under
  GPL-2.0-or-later. The applicable text is in its `LICENSE.txt`. It entered this
  repository in commit `c3313fb20796522f43c177fbd071b069384bc2aa` from Azahar
  revision `beb5681ee7f85586501b16b083a961b707092cd7`. Fifteen imported source
  files have identical Git blob identities at that revision; the remaining
  source and compatibility-shim differences are recorded in
  `docs/AZAHAR_AUDIO_PROVENANCE.md`.
- `tools/sm3dl_release/ctr_rom.py` adapts the bounds and backwards-LZSS
  semantics of Azahar's NCSD/NCCH loader at the same revision for Forge's
  decrypted cartridge-image importer. It is GPL-2.0-or-later and retains an
  explicit source-file notice.
- `tools/three_ds/input/three_ds_input.cpp`, `three_ds_sdl_controller.h` and
  `runtime/three_ds_recomp/include/ship/controller/physicaldevice/SDLControllerSetup.h`
  adapt the SDL motion coordinate/unit mapping, normalized touchpad input and
  extended PlayStation report setup from `src/input_common/sdl/sdl_impl.cpp`
  at Azahar revision `c2237de04d8c08cb5ad0ba3fb98e5a9640203257`
  (Citra/Azahar contributors, GPL-2.0-or-later). Device selection and event
  ownership remain in TriAevum's shared input layer; no donor event thread
  or renderer is imported.

- `tools/sm3dl/third_party/ctr_open_source_archives` carries the open-source
  replacement system data archives (shared font, Mii resources, country list,
  NG word list) that Azahar embeds from `externals/open_source_archives` at
  revision `e9b14fd1d9a115b21d3321b6f967407582d2c08c`, generated by
  [citra_system_archives](https://github.com/B3n30/citra_system_archives)
  (GPL v2; its tools say "or any later version"). The shared font glyphs are
  rasterized from Montserrat (SIL OFL 1.1) and GNU Unifont (GPL-2.0-or-later
  with the GNU Font Embedding Exception). License texts, hashes and origin are
  in that directory's `README.md`. `sm3dl_native_a32_ctr_system_archives.cpp`
  adapts Azahar's `DecompressLZ11` and `BCFNT::RelocateSharedFont`
  (GPL-2.0-or-later).

Azahar's license text and source availability requirements apply to combined
distributions that consume these files.

The read-only transferable shader-cache importer follows Citra's legacy
`gl_shader_disk_cache` format and Azahar's successor (GPL-2.0-or-later,
including yuzu donor notices). It preserves the two explicit stage-enum
dialects instead of interpreting driver binaries. The imported shaders are
regenerated by the PICA frontend; user cache payloads are not included
in this repository.

The Android port also imports Azahar/Citra's actual touchscreen overlay in
`ports/android/controls` under GPL-2.0-or-later: four Kotlin drawing/input classes,
overlay preferences, button identifiers and their original artwork/layouts.
`donor_manifest.json` records the snapshot and per-file hashes; `license.txt`
retains the donor license. TriAevum changes the host boundary and namespace,
not the controller artwork or gesture algorithms. The isolated input adapter
reproduces Azahar JNI's axis normalization. See the module README for tested
scope and the remaining in-game integration; this is not an Android release.

## SDL2 and controller mappings

The Windows runtime links SDL2 statically for window, audio and controller
services; no separate `SDL2.dll` is required by this build. SDL2 2.32.10 is
licensed under zlib; its notice is in `LICENSES/SDL2-zlib.txt`.

`runtime/sm3dl_resources/gamecontrollerdb.txt` is an unmodified copy from
[SDL_GameControllerDB](https://github.com/mdqinc/SDL_GameControllerDB) at commit
`28a856f2b92da8891b161acd0abd64fbf4445d97`, SHA-256
`f6cb9252c3c3790c3513c7d279e5b4b37b0d75d739f6a573f3a55471914fbde6`.
The release ships it as `resources/gamecontrollerdb.txt` together with its
zlib notice in `LICENSES/SDL-GameControllerDB-zlib.txt`. These community
mappings supplement SDL's built-in controller database.

## Zstandard

The runtime links [Zstandard](https://github.com/facebook/zstd) 1.5.6 (release
archive SHA-256
`8c29e06cf42aacc1eafc4077ae2ec6c6fcb96a626157e0593d5e82a34fd403c1`) statically
to compress save states. Zstandard is dual-licensed upstream under BSD and
GPL-2.0; TriAevum uses it under the BSD license, copyright Meta Platforms, Inc.
and affiliates. Its notice is in `LICENSES/zstd-BSD-3-Clause.txt`.

## NVIDIA NRI

The primary renderer uses
[NVIDIA Rendering Interface](https://github.com/NVIDIA-RTX/NRI), pinned by the
current integration to revision `4b485316463969f182db15e67aad2aec2f40a3d7`.
NRI is licensed under the MIT License, copyright 2021 NVIDIA Corporation.
TriAevum must ship that notice with runtime binaries that contain NRI.

NRI is distinct from proprietary NGX/DLSS SDK components. The runtime is built
with NRI's NGX support disabled; NGX is only in the DLSS module below.

## NVIDIA DLSS (separately licensed DLSS module)

Upscaling by NVIDIA DLSS. NVIDIA and DLSS are trademarks and/or registered
trademarks of NVIDIA Corporation. TriAevum is not sponsored or endorsed by
NVIDIA.

The DLSS module (`triaevum_dlss.dll`, `libtriaevum_dlss.so`; source in
`runtime/three_ds_recomp/src/fast/dlss/`) links the NGX SDK library from
NVIDIA's public [DLSS SDK](https://github.com/NVIDIA/DLSS) and is distributed
beside NVIDIA's DLSS runtime (`nvngx_dlss.dll`,
`libnvidia-ngx-dlss.so.<version>`), both unmodified and from the same SDK
release. They are NVIDIA's property, under the NVIDIA RTX SDKs licence (which
desktop packages reproduce as `LICENSES/NVIDIA-DLSS-SDK-LICENSE.txt`), not under
TriAevum's GPL. This repository holds neither NVIDIA's files nor that licence
text: a desktop build downloads them from NVIDIA's SDK release, and the Switch
build does not use them; the module's own integration code is MIT. See the module's
licence (`LICENSES/dlss-LICENSE.md`) and this file. Without the module, DLSS is not offered.

## AMD FidelityFX SDK (FSR runtime)

On Windows, FSR runs through AMD's signed FidelityFX runtime
`amd_fidelityfx_vk.dll` from the [FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK)
(`PrebuiltSignedDLL/`), which NRI loads by name. The FidelityFX SDK is
licensed under the MIT License, copyright Advanced Micro Devices, Inc.; its
notice is in `LICENSES/FidelityFX-SDK-MIT.txt`.

## AMD FidelityFX CACAO

The optional original CACAO provider integrates
[AMD FidelityFX CACAO](https://github.com/GPUOpen-Effects/FidelityFX-CACAO)
at revision `0ddca95e6714727a252ead345591ca8f2598f261`.
Its upstream MIT license is reproduced below and must accompany binaries
containing this provider.

Copyright (c) 2020-2021 Advanced Micro Devices, Inc. All rights reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.

## Intel XeGTAO

The multiscale GTAO shader in
`runtime/three_ds_recomp/src/fast/renderer/gtao_shader.cpp` adapts the
normal-relative radius falloff from [Intel XeGTAO](https://github.com/GameTechDev/XeGTAO).
This is not an unmodified integration of the complete XeGTAO implementation.
The upstream [MIT license](https://github.com/GameTechDev/XeGTAO/blob/master/LICENSE)
is retained in source and reproduced here for binary distributions.

Copyright (C) 2016-2021, Intel Corporation

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

## Godot Engine screen-space contact shadows

The optional contact shadows of the directional shadow light,
`runtime/three_ds_recomp/src/fast/sm3dl/contact_shadow_shader.cpp` and
`runtime/three_ds_recomp/src/fast/sm3dl/contact_shadows.cpp`, port
`servers/rendering/renderer_rd/shaders/effects/screen_space_contact_shadows.glsl`
and `SSEffects::screen_space_contact_shadows` from
[Godot Engine](https://github.com/godotengine/godot) 4.8 (pull request 118045).
Godot's implementation follows the screen-space shadows technique Bend Studio
presented for Days Gone; no Bend Studio code is included here. The changes (the
depth and sampler bindings, the camera depth of the shadow casters, the
far-plane write) are listed in the files. The upstream
[MIT license](https://github.com/godotengine/godot/blob/master/LICENSE.txt) is
retained in source, in `LICENSES/Godot-MIT.txt` and here for binary distributions.

Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md).
Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

## iMMERSE (Pascal Gilcher)

The upstream TriAevum project ported MXAO from `Shaders/MartysMods_MXAO.fx` of
[iMMERSE](https://github.com/martymcmodding/iMMERSE) at revision
`f57d3afa1ebe5d1fd6152d4f6fb9a2e75bd1d1cb`, by Pascal Gilcher
([Marty's Mods](https://martysmods.com)). iMMERSE is not under an open-source
license, and the author's permission covered only the TriAevum project, so the
port is not part of this repository; see
[the exception above](#exception-the-immerse-module).

## TopScreen single-screen modifications

The upstream's title-owned UI contract for Ocarina of Time 3D
(`tools/oot3d/ui_contract`, imported from Zelda3drecomp revision
`2cec5ef08305fbe1e4fe00efaf3f2467ff5228b1`) was removed from this fork with the
other Ocarina of Time 3D modules.

TriAevum's single-screen presentation began as an independently maintained
typed reimplementation of behavior observed in the TopScreen modifications for
OoT3D; the generic single-screen code that descends from it remains in this
fork, and the OoT3D-specific parts were removed. The official 2.1.1 archive is
identified by SHA-256
`e0c143c872ccf4ad72033caab768753b147a4033d260a701204a63ee6bc16df4`; its IPS,
injected ARM payload and CTXB assets are not part of this repository.

Credit is due to the original TopScreen mod author **M-1**, credited for reverse
engineering, programming and testing on the
[official mod page](https://gamebanana.com/mods/695893). That page also credits
RobertoNessy for free-camera work, HenrikoMagnifico for HD textures, and Nintendo
and Grezzo for the original game. These credits are not a redistribution license.

Public source used only as corroboration includes:

- [tristangnl/OoT3D_Standalone_Free_Cam_CPP](https://github.com/tristangnl/OoT3D_Standalone_Free_Cam_CPP),
  at commit `fb752e64` as recorded in the semantic-port document;
- [Roberto-Nessy/OoT3D_Standalone_Free_Cam](https://github.com/Roberto-Nessy/OoT3D_Standalone_Free_Cam),
  credited by the former as the original standalone free-camera work;
- [OTPR26/OOT3DHud](https://github.com/OTPR26/OOT3DHud), also known as Ocarina
  Reframed, whose own GPL-3.0-or-later and inherited notices apply to any code
  actually copied from it.

These references do not grant permission to redistribute the original mod
archive. Project-authored reverse engineering and typed source changes remain
traceable through this repository's Git history.

## Forge and runtime binary dependencies

Windows `TriAevumForge.exe` embeds CPython 3.13; the initial Linux Forge build
embeds CPython 3.12. Both include Capstone 5.0.7 and the PyInstaller
6.16.0 bootloader. Their license texts, including PyInstaller's bootloader
exception, are distributed under `LICENSES/`. PyInstaller is a packaging tool;
its presence does not change the license selected for TriAevum source.

Developer-only Forge build commands can invoke LLVM 22 tools `clang-cl.exe`,
`llvm-lib.exe` and `lld-link.exe`. LLVM is licensed under Apache-2.0 WITH
LLVM-exception; the Apache 2.0 text and LLVM exception are distributed under
`LICENSES/`. These tools, their compiler-rt builtins and the whole-AOT support
archive are title-neutral and contain no game code or content.

Portable Forge builds include [certifi](https://github.com/certifi/python-certifi)
2026.7.22 and its Mozilla root certificate collection to verify HTTPS downloads
independently of the build host's OpenSSL CA paths. Certifi is MPL-2.0 licensed;
its distribution metadata and license are included in the frozen bundle.
Certificate and hostname verification remain enabled.

Forge embeds the minimal nlohmann/json forward-declaration headers needed by
the generated source interface. nlohmann/json is MIT licensed, copyright
2013-2025 Niels Lohmann; its notice is distributed as
`LICENSES/nlohmann-json-MIT.txt`.

The Windows runtime package includes `shaderc_shared.dll` from the pinned
Vulkan SDK used for the release build. shaderc is licensed under Apache-2.0;
the applicable license is distributed as `LICENSES/shaderc-Apache-2.0.txt`.
Its Visual C++ runtime dependencies (`msvcp140.dll`, `vcruntime140.dll`,
`vcruntime140_1.dll`) are deployed beside the executable from Visual Studio's
redistributable directory; see `LICENSES/Microsoft-Visual-Cpp-Runtime.md`.
The system Vulkan loader and display driver are machine prerequisites and are
not redistributed by TriAevum.

## NXVK Switch compatibility adapter

`ports/switch_vulkan_probe/nxvk_newlib_compat.cpp` is adapted from
[`PalindromicBreadLoaf/nxvk`](https://github.com/PalindromicBreadLoaf/nxvk),
file `switch/smoke/nvk_compat.c` at commit
`69ec283dbda64e65347a36274efb349122e85363`. Its GPL-2.0-or-later notice is
retained in source and the license is copied at
`ports/switch_vulkan_probe/COPYING`. The probe is isolated from current product
targets.

## Nintendo Switch homebrew toolchain and services

The Switch build links [switchbrew/libnx](https://github.com/switchbrew/libnx)
(ISC License, copyright the libnx Authors) and, for its deko3d renderer,
[devkitPro/deko3d](https://github.com/devkitPro/deko3d) (zlib License), both
obtained through devkitPro (devkitA64).

The console compiles shaders with [devkitPro/uam](https://github.com/devkitPro/uam)
(commit `5a5afc2`), which the build kit fetches, patches and links into the
Switch program as a static library (`tools/sm3dl/uam/`): fincs's own files are
under the zlib License (copyright 2018-2020 fincs), the parts imported from Mesa
under the MIT License (copyright 1999-2007 Brian Paul); see UAM's `LICENSE`.
`tools/sm3dl/uam/uam-switch-library.patch` is the alteration (a C interface and a
static library) and marks the altered version as such.

The notices of libnx, deko3d, and UAM (plus devkitPro's libcurl/mbedtls for the opt-in HTTPS
updater) must accompany binary distributions of the Switch runtime (`sm3dl.nro`) and of the
prebuilt Switch runtime archive.

The prebuilt Switch runtime archive and standalone setup bundles also carry the port's own host
programs (`sm3dl-switch-setup`, `sm3dl-aot-gen`, and `starboard-kit-tools`), built from
[starboard-recomp](https://github.com/starboard-nx/starboard-recomp)
(GPL-3.0-or-later; the corresponding source is the commit named in the release / archive
`manifest.json`). They link the Rust standard library statically (MIT OR Apache-2.0, the Rust
Project Developers) and, in the static Linux build, musl libc (MIT, Rich Felker et al.); the Rust
toolchain's `share/doc/rust/COPYRIGHT-library.html` and musl's `COPYRIGHT` (kept here as
`LICENSES/musl-COPYRIGHT.txt`) accompany binary distributions in `LICENSES/third_party/`
(`kit/build-prebuilt-runtime.sh`, listed in its `manifest.json`).

`tools/sm3dl/native_game_runtime/sm3dl_switch_clocks.cpp` reads clocks through
the IPC interface of [retronx-team/sys-clk](https://github.com/retronx-team/sys-clk)
(Beer-Ware License, Revision 42, the sys-clk authors). Only the command numbers
and the `SysClkContext` layout are reproduced, from
`common/include/sysclk/clock_manager.h`; no sys-clk code is linked.

## Techniques adopted from other Switch ports

- [centollOS/SwitchWaker](https://github.com/centollOS/SwitchWaker) and
  [SwitchWakerHD](https://github.com/centollOS/SwitchWakerHD) (MPL-2.0): the
  pthread wrapping approach of `sm3dl_switch_threads.cpp`, Mesa cache patches,
  thread placement and the Switch performance study behind several changes.
- [TheMoonPeople/Chronicle](https://github.com/TheMoonPeople/Chronicle), pull
  request [#205](https://github.com/TheMoonPeople/Chronicle/pull/205) (Switch
  port by columna1): guard pages placed with `svcSetMemoryPermission`, the idea
  behind the diagnostic allocator `sm3dl_switch_guard_alloc.cpp`. No code was
  copied; the allocator is an independent implementation.

## Other dependencies

Dependencies obtained through CMake, vcpkg or platform SDKs retain their own
licenses. Release construction must generate a resolved dependency inventory
and include all required notices. A dependency being downloadable at build
time does not imply that its binaries may be redistributed.
