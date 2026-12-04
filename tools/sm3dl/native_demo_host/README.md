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
| `input_timelines/` | Deterministic input timelines for qualification runs (for example `kokiri_renderer_parity.json`, used by `scripts/sm3dl/Invoke-Sm3dlNativeGameRendererParity.ps1`). Diagnostic input only; never consulted by an interactive run or used as a source of gameplay values. |
| `lighting_tables/sm3dl_pica_lighting_semantics.json` | Lighting semantics read by the asset tool's playable pack (`sm3dl_asset_tool/playable_pack.py`). |
| `sm3dl_pica_trace_import.py` | Normalizes an Azahar PICA command-list trace into JSON (`scripts/sm3dl/Convert-Sm3dlNativePicaTrace.ps1`). |
| `sm3dl_pica_command_list_watchlist.py` | Builds Azahar memory-watch ranges from a PICA frame JSONL dump (`scripts/sm3dl/Invoke-Sm3dlKokiriSlot5EmulatorDump.ps1`). |
| `sm3dl_pica_light_origin_probe.py`, `sm3dl_pica_native_origin_audit.py` | Diagnostic audits that trace observed PICA state back to native asset or code.bin evidence. The emulator trace is a query source only. |

## Deterministic renderer parity

The game accepts a test-only input timeline together with a fixed time step;
interactive runs keep keyboard input and wall-clock timing. The Kokiri parity
runner drives both renderers through the same updates, captures each
framebuffer through the rendering API, compares runtime checkpoints and applies
an RMSE threshold to rasterization differences:

```powershell
.\scripts\sm3dl\Invoke-Sm3dlNativeGameRendererParity.ps1
```

## Azahar PICA writer trace

For trace-backed provenance of vertex-shader uniform uploads, generate Azahar
memory-watch ranges from a frame JSONL dump:

```powershell
python .\tools\sm3dl\native_demo_host\sm3dl_pica_command_list_watchlist.py `
  --input I:\sm3dl\captures\azahar_pica\sm3dl_pica_frame_000000.jsonl `
  --output I:\sm3dl\captures\azahar_pica\derived\watch_addresses.txt `
  --summary-out I:\sm3dl\captures\azahar_pica\derived\watch_addresses.summary.json
```

Use the watchlist with the dedicated Azahar Dynarmic writer hook, not the
generic memory watchpoints:

```powershell
$env:SM3DL_PICA_WRITER_TRACE='1'
$env:SM3DL_PICA_WRITER_TRACE_WATCHLIST='I:\sm3dl\captures\azahar_pica\derived\watch_addresses.txt'
$env:SM3DL_PICA_WRITER_TRACE_OUTPUT='I:\sm3dl\captures\azahar_pica\derived\sm3dl_pica_writer_trace.csv'
$env:SM3DL_PICA_WRITER_TRACE_MAX_ROWS='50000'
```

The resulting CSV gives the guest PC/LR/SP/R0-R12 context of the CPU writes
that touch those command-list words.
