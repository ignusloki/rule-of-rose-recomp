# Building the Mac port

Use [ignusloki/rule-of-rose-recomp](https://github.com/ignusloki/rule-of-rose-recomp)
on `codex/macos-port` as the Mac baseline. The fork's `main` tracks
[Pedro Pinho's upstream](https://github.com/ptfpinho23/rule-of-rose-recomp).
This branch includes the card rename fix. Keep updates to the platform layer
in this checkout alongside the upstream runtime.

## Prepare a local app

You need a Mac with Apple's Clang and macOS SDK, Python 3 (tested with
3.13), and a matching disc image. Start at the repository root.

```sh
python3 -B recomp/macos/test.py
python3 -B recomp/macos/build.py --game ntsc "/path/to/your/disc.iso"
```

The test uses temporary cards. It exercises memory aliases, coroutine
switching and restart, floating-point state, and save completion for both
regional card names. It does not need game data. With access to a Metal
device, run `python3 -B recomp/macos/test.py --gpu` to also draw a pair
of triangles offscreen and check the blended and untouched pixels. This
test fails if no supported GPU is available.

The build defaults to your Mac's architecture. Use `--arch arm64` or
`--arch x86_64` to cross-compile and `--jobs 2` to reduce memory use.
The available editions are `ntsc` (SLUS-21448) and `pal` (SLES-54218).
The first build downloads libchdr and decoder notices using the upstream
release checksums. An arm64 host or target also needs the pinned sse2neon
header and license. The build and GPU test verify the SHA-256 of the
[MoltenVK 1.4.2 macOS archive](https://github.com/KhronosGroup/MoltenVK/releases/tag/v1.4.2).
The app links the universal static library and includes its license. An
installed Vulkan SDK is unnecessary. Downloads are cached in `build/macos/deps/`.

Preparation checks the executable against `recomp/games.py`, runs the EE
and VU generators locally, builds a single native executable, and signs the
app ad hoc. The final line prints the app path under `build/macos/`.
The app includes code generated from your game. Keep the app, input disc,
saves, generated files and test captures private.

## Launch and saves

Open the app and select the image used for preparation. You can also use
the executable inside the app with `--iso`. For example, replace the two
paths below with your own paths.

```sh
app="/path/to/Rule of Rose.app"
disc="/path/to/your/disc.iso"
"$app/Contents/MacOS/ror" --iso "$disc" --scale 1
```

The default card is in `~/Library/Application Support/Rule of Rose/<serial>/mc0/`.
Each edition gets a separate folder. Rebuilding the app leaves these files
alone. To try an existing card, copy its whole folder first and point
`ROR_MC_DIR` at the copy containing the regional save directory. Keep an
untouched backup. The app does not import or convert other save formats.

| Keys on a US keyboard | Action |
| --- | --- |
| Arrow keys | Directional pad |
| Z, X, A, S | Cross, Circle, Square, Triangle |
| Q, W, E, R | L1, R1, L2, R2 |
| Return, Delete | Start, Select |
| Option-Return or F11 | Full screen |
| Escape or Command-Q | Quit |

## Check the US opening

With `app` and `disc` set as above, this uses a fresh card and the upstream
input script. It runs without a display or real-time pacing.

```sh
mkdir -p build/recomp/shots
card="$(mktemp -d)" && ROR_MC_DIR="$card" "$app/Contents/MacOS/ror" \
    --iso "$disc" --no-window --no-sync --frames 18000 --shots 500 \
    --script "$(cat recomp/tools/script-uphill-ntsc.txt)"
```

Inspect the title, book, road and uphill sign in `build/recomp/shots/`.
Move any previous captures you need before repeating the run.

## Hardware rendering

By default the Mac build runs the upstream hardware GS at native internal
resolution. MoltenVK translates its Vulkan commands and SPIR-V shaders to
Metal. The window exposes its Metal layer as a surface for direct presentation.
Use `--renderer software` for the CPU reference and `--internal 2` to try
twice the native resolution on the GPU. The existing `--fps 60` option requests
the upstream interpolating presenter. It leaves the game clock unchanged.

Check the log for both `[gs] hardware renderer on` and `[gs_hw] swapchain`.
When no suitable device is found the game falls back to software. If only
the surface fails, GPU output can still reach the window via CPU readback.
Use a windowed run without `--no-sync` to measure presentation. With
`ROR_METAL_TIMING=1`, exit logs report the positive Metal timestamps and
average rate between the first and last. This counts presentations, including
repeated pictures. Zero positive timestamps means there is no measurement.

For matched road measurements, see [Profiling the Mac player](PROFILE.md).
The detailed probes are excluded from normal builds.

## Current limits

Audio uses AudioQueue. GameController provides input, with no vibration yet.

The US ISO has run on Intel through the sign sequence. Load Game also
recognized existing March and April saves and entered their respective
scenes. An IPU bitstream warning occurred during the intro with and without
a scripted skip. Apple Silicon has been cross-built and signature-checked
only. Live controller behavior, PAL gameplay, full-game CHD playback and
sustained 60 FPS with stable audio still need verification.
