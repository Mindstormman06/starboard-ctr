# The kit's PGO profile

The build kit compiles the translated game code with GCC's profile-guided optimisation (PGO).
Without this profile, the translated game code runs roughly half as fast (in emulator benchmarks,
World 3-2 game logic dropped from 19.3 ms to 9.8 ms per frame with PGO enabled).

To keep Git history lean and free of recurring binary blobs, the ~10.4 MiB of `.gcda` counters and
`hot-functions.txt` are distributed as a compressed GitHub Release archive (~624 KiB with `zstd`)
rather than committed directly to Git. Only `profile.json` lives in the repository:

- **`profile.json`**: records `archive_url`, `archive_sha256`, `generated_sha256`, `gcc_version`,
  and the exact `generator_options` used for the training build.
- **Release archive (`sm3dl-pgo-profile-<tag>.tar.zst`)**: contains:
  - `gcda/`: GCC's counter files from a training run (how often each branch of the generated C++
    executed), one per generated shard under neutral names; `kit/inside.sh` renames them to match
    the kit's build folder. They contain no game code or assets.
  - `hot-functions.txt`: the functions executed in that training run, by address, with their call
    counts; the generator groups them together (`--hot-functions`, `--hot-shards 100`).

During a build, `kit/fetch-release-files.sh` downloads the archive from `archive_url` (reusing the
cached copy in `out/.work/pgo-profile/` on later runs) and verifies `archive_sha256`. `kit/inside.sh`
then translates with `generator_options` and verifies both `generated_sha256` and `gcc_version`
before enabling `-fprofile-use`. If the digest or compiler version differs, or no profile is
available, the kit stops rather than silently producing slower code.

## Local overrides and updating

- `PROFILE_DIR=/path/to/dir`: use a local unpacked folder containing `gcda/` and `hot-functions.txt`.
- `PROFILE_ARCHIVE=/path/to/sm3dl-pgo-profile.tar.zst`: use a local packed profile archive.
- `PROFILE_URL=...` (optional `PROFILE_SHA256=...`): fetch from a custom URL.
- `KIT_ALLOW_NO_PROFILE=1`: build without PGO (slower game code).

When the generator's output changes, collect a fresh profile from an instrumented training build,
pack it with `kit/pack-profile.sh <src_dir> <out_dir> <tag>` (inside `sm3dl-kit:2` or with `zstd`),
upload the resulting `.tar.zst` to GitHub Releases, and update `archive_url`, `archive_sha256`,
`gcc_version`, and the digests in `profile.json`. `generated_sha256` must always be computed over
the **training build's own** generated C++ directory, and `generator_options` must match that build
exactly so every kit run reproduces the same generated files byte for byte.
