# Profiling the Mac player

Use the same disc, scale, script, frame limit and skip policy across runs.
The US script in this repository starts walking at field 14000. Display
measurements need an unlocked, visible window. Use an isolated card and
a fresh private log per run. No screen recording is required.

## Capture

From the repository root, set `disc` to the US disc path and run

```sh
python3 -B recomp/macos/build.py --profile --game ntsc "$disc"
```

Set `app` to the path printed by this build. The following captures a
windowed run with interpolation. For the standard GPU path remove
`--fps 60`. For software replace `--renderer gpu --internal 1 --fps 60`
with `--renderer software`. Repeat in a fresh directory each time.

```sh
run="$(mktemp -d)" && mkdir "$run/card" &&
ROR_MC_DIR="$run/card" ROR_FAST_UNTIL=13700 ROR_MAC_PROFILE=13700 \
ROR_METAL_TIMING=1 ROR_PERFLOG=1 ROR_AUDIODBG=1 ROR_FPSLOG=1 \
ROR_MAC_GPU=1 ROR_MAC_HASH=1 \
"$app/Contents/MacOS/ror" --iso "$disc" --scale 1 \
    --renderer gpu --internal 1 --fps 60 --frameskip off --frames 18000 \
    --script "$(cat recomp/tools/script-uphill-ntsc.txt)" \
    >"$run/stdout.log" 2>"$run/stderr.log"
python3 -B recomp/macos/summarize_profile.py "$run/stderr.log" 14000 15440
```

Use a normal exit. The player writes a bounded in-memory trace to stderr
at exit. The summary uses a half-open interval with both endpoints present.
The first 300 paced fields in this example cover window setup and settling.
The earlier accelerated fields are unsuitable for timing or audio claims.
For full real-time startup omit `ROR_FAST_UNTIL`. Avoid screenshots, WAV
dumps, overlapping builds or simultaneous players. Repeat with the ordinary
signed build and the same arguments to check the cost of the probes.

## Find CPU hot spots between video callbacks

For a separate diagnostic run, add `ROR_MAC_SAMPLE=1` to the environment
above. Leave `ROR_MAC_PROFILE=13700` set. Use the same signed executable
to resolve the sampled functions. For the busy section of the US road, run

```sh
python3 -B recomp/macos/summarize_profile.py "$run/stderr.log" 15800 17000 \
    --binary "$app/Contents/MacOS/ror"
```

The sampler reads the game thread's current instruction about once per
millisecond outside the video callback and its pacing sleep. Observations
that straddle a field boundary are discarded. The report checks the text
section against the recorded size and CRC before using the executable's
symbols. Counts describe where that thread was observed, including waits.
They do not measure exclusive CPU time or identify callers. Inlined work
is charged to its containing function. Outlined cold blocks are counted
with their parent function. The generated total includes guest
functions named `f_XXXXXXXX`. External code and failed reads have separate
counts. Use a run without sampling to measure delivery rates.

## Reading the results

- The game runs at 60000/1001 fields per second on NTSC. A pair of fields
  normally produces one new game picture on the road. Compare elapsed time
  with the budget for two fields, approximately 33.37 ms. The frame-skip
  count covers skipped game draws. It excludes unsampled interpolation
  packages, repeated pictures and missed display deadlines.
- Positive Metal timestamps are associated with drawables obtained in the
  interval. Callbacks can arrive later or out of order. An interval over
  25 ms is a useful miss indicator on a 60 Hz display. A submitted image
  with no positive timestamp cannot establish that it was shown. Rates
  are suppressed if timestamps span less than 95% of the requested time.
  This also excludes very short ranges. Check the zero and missing counts.
- `ROR_MAC_HASH=1` adds a diagnostic pixel copy and CRC32. One stable
  swapchain, sequential acquisition and no presentation errors are required
  for matching by ordinal. Check the log for surface recreation. The GPU
  path reads a separate slot after its existing fence signals. The software
  path hashes the source of the blit. A changed checksum measures a change
  in pixel data, which can include effects or UI. It cannot certify smooth
  animation. Missing hashes leave the change rate unavailable.
- `ROR_MAC_GPU=1` requests Vulkan timestamp pairs around each recorded
  command buffer. Zero or unsupported timers do not establish device cost.
  These spans include transfers and barriers, and can overlap CPU work.
  Software GPU times cover only the Metal blit. Queue submission, lock,
  acquire, present and fence times are host wall times per game field.
  They can nest in other spans. Avoid adding them to the CPU or GPU totals.
- Game-thread CPU includes the video callback. Pairing is part of video
  work. The upstream performance log further splits VU work and graphics
  command handling. Its GPU counter measures fence waits. The interpolating
  presenter runs separately. Its replay metrics are per presentation.
  The upstream cut counter also includes low-confidence matches.
- When available, `geometry` splits preparation into VU input matching,
  primitive pairing and validation, shared-vertex welding, and publication
  including submission. These are mean wall times per picture boundary,
  already included in pairing time. Compare their sum to the two-field
  budget, not the per-field average. Older logs omit this breakdown.
- The upstream starvation count models a queue. The Mac trace counts
  20 ms buffers returned by AudioQueue, full-queue drops, and fields for
  which the mixer stretches sound. A zero outstanding buffer count means
  the application has no more queued buffers. Audio already handed to the
  device may still play. These metrics alone cannot prove audible glitches.
  Compare identical live routes before declaring audio acceptance.

Use `python3 -B recomp/macos/test_profile.py` for the log reader tests.
The storage test grows the recorded lists, cycles the four presenter slots
and simulates consecutive missed publications while checking earlier vertices
and midpoint samples. On macOS, run from the repository root after setting
up the build dependencies (Apple Silicon uses the cached SIMD headers).

```sh
work="$(mktemp -d)" &&
clang -O2 -DGS_HW -Irecomp/rt -Ibuild/macos/deps/sse2neon \
    -ffunction-sections -Wl,-dead_strip recomp/tools/interp_storage_test.c \
    -o "$work/interp_storage_test" && "$work/interp_storage_test"
```

The VIF UNPACK test compares vector memory and register state with the
general decoder. It covers the full first mask byte for both V2-32 and
V3-32, unaligned packets, difference modes, wrapping, and fill cycles.
It runs without a disc.

```sh
work="$(mktemp -d)" &&
clang -O2 -Irecomp/rt -Ibuild/macos/deps/sse2neon \
    -ffunction-sections -Wl,-dead_strip recomp/tools/vif_unpack_test.c \
    -o "$work/vif_unpack_test" && "$work/vif_unpack_test"
```

For a route-specific check, capture a short VIF1 stream with
`ROR_VIFDUMP` and `ROR_VIFDUMPN` on the hardware renderer. Replay the
same local capture with both versions of `recomp/tools/vubench.c`.
Check the output hash and counts before comparing times. The benchmark
discards the graphics output, so measure displayed pictures separately.

The VU timing test checks the divider and elementary function unit against
single-instruction countdowns. It includes pending results on return to
the interpreter, simultaneous waits and reads, status checks, and literals.

```sh
work="$(mktemp -d)" &&
clang -O2 -Irecomp/rt -Ibuild/macos/deps/sse2neon \
    -ffunction-sections -Wl,-dead_strip recomp/tools/vu_delays_test.c \
    -o "$work/vu_delays_test" && "$work/vu_delays_test"
```

Rebuild the VU1 header with each version of the generator when comparing
replays. Use the same stream with `ROR_VUFAST=0` to check the interpreter.
For road comparisons, record the CPU speed limit throughout each run
with `pmset -g therm`. Compare the same range of game fields under similar
limits. A reported limit of 100% does not guarantee identical CPU clocks.

Keep the signed app, diagnostics, disc and cards private.
