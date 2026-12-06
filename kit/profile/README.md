# The kit's profile

The owner's decision (2026-12-06): performance with no compromise, so the kit builds the translated
game code with GCC's profile-guided optimisation like the port's own builds. In the emulator the
game code took about twice as long without the profile (World 3-2, 2026-12-03: 19.3 against 9.8 ms
per frame).

To keep Git history lean and free of recurring binary blobs, the 10.4 MiB of `.gcda` counters and
`hot-functions.txt` are distributed as a compressed GitHub Release archive (~624 KiB with `zstd`)
rather than committed directly to Git. Only `profile.json` lives in the repository:

- **`profile.json`**: records `archive_url`, `archive_sha256`, `generated_sha256`, and the exact
  `generator_options` used for the training build.
- **Release archive (`sm3dl-pgo-profile-<tag>.tar.zst`)**: contains:
  - `gcda/`: GCC's counter files of a training run (how often each branch of the generated C++ ran),
    one per generated shard under neutral names; `kit/inside.sh` gives them the names the kit's
    build folder expects. They hold no game code or assets.
  - `hot-functions.txt`: the functions that ran in that training run, by address, with their call
    counts; the generator places them together (`--hot-functions`, `--hot-shards 100`).

During a build, `kit/inside.sh` downloads the archive from `archive_url` (reusing the cached copy
in `out/.work/pgo-profile/` on later runs), checks `archive_sha256`, translates with
`generator_options`, and checks `generated_sha256` before enabling `-fprofile-use`. If the digest
differs or no profile is available, the kit stops rather than silently producing slower code.

## Local overrides and updating

- `PROFILE_DIR=/path/to/dir`: use a local unpacked folder containing `gcda/` and `hot-functions.txt`.
- `PROFILE_ARCHIVE=/path/to/sm3dl-pgo-profile.tar.zst`: use a local packed profile archive.
- `PROFILE_URL=...` (optional `PROFILE_SHA256=...`): fetch from a custom URL.
- `KIT_ALLOW_NO_PROFILE=1`: build without PGO (slower game code).

When the generator's output changes, collect a new profile (`work/pgo-pipeline.sh`: an instrumented
build and training run in the emulator), pack it with `kit/pack-profile.sh <src_dir> <out_dir> <tag>`
(inside `sm3dl-kit:2` or with `zstd`), upload the resulting `.tar.zst` to GitHub Releases, and
update `archive_url`, `archive_sha256`, and the digests in `profile.json`. Its `generated_sha256`
must always be taken from the **training build's own** generated folder and its `generator_options`
must be exactly the options that build was translated with so a kit run reproduces that folder byte
for byte. (On 2026-12-06 the first version listed one option the training build did not use,
`--huge-function-instructions 7000`, and took the digest from a kit run; the check passed, but four
pieces of the game code, among them the most-run one, were built without their counters. Fixed the
same evening.)
