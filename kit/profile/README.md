# The kit's profile

The owner's decision (2026-12-06): performance with no compromise, so the kit builds the translated
game code with GCC's profile-guided optimisation like the port's own builds. In the emulator the
game code took about twice as long without the profile (World 3-2, 2026-12-03: 19.3 against 9.8 ms
per frame).

- `gcda/`: GCC's counter files of a training run (how often each branch of the generated C++ ran),
  one per generated piece, under neutral names; `kit/inside.sh` gives them the names the kit's own
  build folder expects (GCC names them after each object's path). They hold no game code or
  assets.
- `hot-functions.txt`: the functions that ran in that training run, by address, with their call
  counts; the generator places them together (`--hot-functions`, `--hot-shards 100`).
- `profile.json`: what the profile belongs to. The profile applies only to generated C++
  identical to the training build's, so the kit checks `generated_sha256` after translating and
  stops when it differs (a different game version, or a generator change since the profile was
  made). `KIT_ALLOW_NO_PROFILE=1` builds without it (slower game code).

When the generator's output changes, the laptop collects a new profile (`work/pgo-pipeline.sh`:
an instrumented build, a training run in the emulator, the counters copied here) and updates
`profile.json`. Its `generated_sha256` is taken from the training build's own generated folder and
its `generator_options` are exactly the options that build was translated with: a kit run then
reproduces that folder byte for byte. (On 2026-12-06 the first version listed one option the
training build did not use, `--huge-function-instructions 7000`, and took the digest from a kit
run; the check passed, but four pieces of the game code, among them the most-run one, were built
without their counters. Fixed the same evening.)
