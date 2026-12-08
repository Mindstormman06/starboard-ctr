# SM3DL native application host

This directory began as the launch path of the pre-AOT native demo (Fast3D
demo, cutscene player, mesh viewer, resource and runtime probes, the Python
native-host probe over the standalone data PoC). That demo, its executables
and its Python tooling were removed in 2026-10; the game runs the translated
whole-AOT process only.

What remains:

| Path | Role |
|---|---|
| `sm3dl_demo_host_{context,io,screenshot,window_timing}.{h,cpp}`, `sm3dl_demo_host_types.h` | The application host the game links (`sm3dl_native_application_host`): window, renderer, audio, framebuffer capture, frame timing and the host launch arguments (`Args`). |
| `lighting_tables/sm3dl_pica_lighting_semantics.json` | Lighting semantics read by the asset tool's playable pack (`sm3dl_asset_tool/playable_pack.py`). |

## Deterministic renderer parity

The game accepts a test-only input timeline together with a fixed time step;
interactive runs keep keyboard/controller input and wall-clock timing.

The Azahar PICA trace scripts (`sm3dl_pica_trace_import.py`, `sm3dl_pica_command_list_watchlist.py`,
`sm3dl_pica_light_origin_probe.py`) were removed on 2026-12-08 (commit 9bc9ccce): nothing in the
build or the tests used them. They are in the git history before that commit.
