# Moonlight360 v0.5.0 decoder backport

Status: in progress (branch `experiment/moonlight360-v050-decoder-backport`).
Numbers below are measured on the test console unless marked otherwise.

## Upstream reference

| Item | Value |
|---|---|
| Repository | https://github.com/everythings-gonna-be-alright/moonlight360 (GPLv3; FFmpeg patch LGPL 2.1+) |
| v0.4.1 | `5f8aa78f0a8e0b4283de53e479182d3409a8f856` |
| v0.5.0 | `2d3ee96dfd4f2c312a27949adc1f2c16d3130dc0` |
| Decoder commit | `867d9d0a13625e6dbd7fd1161c4272af54b3eefb` ("AirPlay receiver, and H.264 with deblocking about 20% faster") |
| Benchmark commit | `6748bba0c2243c54d2f00cdc56b915f626e1e83e` (verbench) |
| FFmpeg submodule | `2f5e4b9521db2ae309e5c2dd6e409fab27e1ad99` |

Upstream production tuning (`ff_xenon_tune` default): `8|32|64|128|768|1024|2048|4096` (earlier releases) plus
`0x400000` (MB deblock), `0x2000000` (MPEG-2 16x16 MC), `0x4000000` (largest slice first), `0x8000000` (IDCT8 rows),
`0x10000000` (calm 16x16 skip). Bits `0x10000`–`0x40000`, `0x800000`, `0x1000000`, `0x2000`–`0x8000` are
decbench TEST shortcuts that skip work. They were not imported.

## MoonX360 baseline

- Branched from `feature/ui-next` at `93acbcf` (includes the MPEG-2 decoding merge `9f14f25`).
- Shipping decoder = `xdk/scripts/build_best_performance.py`: FFmpeg 1.2.12 (XBMC-360) + r47c/r47d/r48/v026 patch stack,
  streaming flags `XVMX_ALL & ~XVMX_LOOPFILTER` (VMX QPEL, chroma, IDCT, prefetch; C loop filter), 4 slice threads.
- Toolchain: XDK (Jul12 compiler), unchanged. No XSDK/GCC.

## Mapping

| Upstream | MoonX360 | Classification | Result |
|---|---|---|---|
| `ff_h264_xenon_filter_mb` + `h264_xenon_deblock.h` kernels (0x400000) | `ffmpeg_xbox/h264_mb_deblock.h`, `ml360-mb-deblock.patch`, flag `XVMX_MBDEBLOCK` | Requires adaptation (GCC AltiVec → XDK intrinsics; strengths from FFmpeg 1.2 fast path) | Bit-exact, faster: see below |
| Strengths computed in-register from picture tables | `h264_loop_filter_strength` C hook (`h264_lf_strength.h`, `XVMX_LFSTRENGTH`) | Adapted: FFmpeg 1.2 had no non-x86 hook, so the fast MB path never ran on Xbox | Exact; alone slightly slower; required by the MB kernels |
| Calm 16x16 skip (0x10000000) | Covered: the fast path's `edges==1` case plus pruned strengths. The MB kernel call is a no-op when every strength is 0 | Superseded | — |
| `decode_slice_ordered` largest first (0x4000000) | `r47d-long-slices.patch` (postponed-deblock path); `ml360-largest-first-all.patch` + `XVMX_SLICEORDER` extends to idc 1/2 | Already implemented (idc 0) / extended (idc 1/2) | idc 1: avg −0.45 ms, p95 −0.5…−0.9 ms, 3 runs, promoted |
| CABAC `CC_GET` inline + `xenon_get_cabac_reg` gt1 run | `ml360-cabac-inline.patch` (opt-in `XDK_ML360_CABAC=1`) | Directly portable (same FFmpeg idiom) | Not validated: every capture is CAVLC, so the code never ran. Kept out of the default build |
| IDCT8 in-vector rounding, word row stores (0x8000000), DC splat without LHS | `h264_vmx.c` `idct8_add_vmx`, `idct_dc_add_vmx`, `store_words` | Already implemented | — |
| `XV_SPLAT_*` inline asm | XDK `__vsplth/__vspltb/__vspltw` intrinsics | Not needed (GCC-specific) | — |
| QPEL/chroma Xenon kernels, `xenon_whole_pixel_mb` | MoonX360 VMX QPEL/chroma (v0.2.6 opt A/B) | Already implemented (separate design) | not re-benchmarked |
| MPEG-2 16x16 direct MC (0x2000000) | — | Requires adaptation; no MPEG-2 capture for offline validation | pending |
| 6 hardware threads (coordinator 2, workers 3,4,5,0,1) | Existing thread matrix (3/4/5 workers) | Superseded: 4 measured best on this pipeline | — |
| AirPlay, frame threading, 32-frame backlog, pacing up to 400 ms, XDBK_TUNE | — | Excluded (latency) | — |
| decbench TEST bits (skip filters / idct / hot reference window) | — | Unsafe benchmark shortcuts | Not imported |

## Phase A: per-macroblock deblocking

- The strength hook alone is correct (host test: 45.5M block edges, 0 mismatches, mutation-checked) but adds about
  0.15–0.5 ms per frame. It is never enabled on its own.
- MB kernels: startup selftest compares 3000 random macroblocks (all e0/inner/t8/intra combinations, both chroma
  phases) against FFmpeg's C edge filters in the fast path's order. Result: PASS.
- Generated code: all 26 kernels fully inlined, 0–3 stack vector accesses per kernel (no transposition through memory).

Console, offline replay, 600 frames, 8 encoded slices, 4 threads, same binary (ms):

| Capture / run | Shipping (A) | Shipping repeat | Strength only (B) | MB deblock (C=D) | MB deblock repeat |
|---|---|---|---|---|---|
| GTA5 720p60 r1 (build a2) avg/p95/p99 | 15.68/18.40/20.84 | — | 16.24/18.92/20.99 | 15.62/17.70/19.73 | — |
| GTA5 720p60 r2 (build a3) | 15.72/18.47/20.96 | 15.66/18.47/21.03 | 15.87/18.44/20.52 | 15.41/17.59/19.41 | 15.36/17.51/19.45 |
| CJ 720p60 r1 (build a3) | 13.47/20.41/21.82 | 13.49/20.17/21.88 | 13.87/20.78/21.82 | 13.39/19.58/21.32 | 13.40/19.69/21.06 |

All configurations: 0 frame-hash mismatches against "C full" (scalar per-edge reference).
C and D are the same configuration: the kernels live in FFmpeg's fast path, which needs the strength hook.

## Benchmark notes

- `fast_flag_effective` in the report header reflects the bench folder's streaming setting, not the FULL runs.
  `open_h264` sets `CODEC_FLAG2_FAST` only for runs with `fast_decode`, so FULL configs filter normatively.
- Captures report `encoded_slices=8` in their sidecars.
- These are offline throughput numbers; live streaming latency is not measured here.

## Rollback

All new paths are off unless their flag is set (`XVMX_LFSTRENGTH`, `XVMX_MBDEBLOCK`, `XVMX_SLICEORDER`). The CABAC
patch is compile-time: remove `ml360-cabac-inline` from `BATCH16_PATCHES` in `build_best_performance.py`.

## Licensing

The adapted kernels come from Moonlight360's FFmpeg patch (LGPL 2.1 or later, as FFmpeg). MoonX360 is GPLv3, which is
compatible. The copied tables are FFmpeg's (`h264_loopfilter.c`). Attribution is in each new file's header.

GTA5 r3 (build a3): Shipping 15.62/18.42/20.35, repeat 15.74/18.44/20.73; MB deblock 15.41/17.46/19.28,
repeat 15.41/17.51/19.24. Over three GTA5 runs, MB deblock p95 is 0.9 ms (5%) lower and avg about 0.3 ms lower.

## Phase B: largest slice first

`r47d-long-slices.patch` already sorted slice jobs by `gb.size_in_bits` when slices outnumber threads, but only on the
postponed-deblock path (`deblocking_filter == 1`). Streams with deblocking off (idc 1) or slice-local (idc 2) kept
raster order. `ml360-largest-first-all.patch` applies the same sort to those streams (`XVMX_SLICEORDER`). Those slices
are independent in FFmpeg's slice threading, whose job order was already arbitrary. The original array is kept for the
raster filter pass, and return codes are restored by index.

GTA6 idc 1 720p60, 8 slices, 4 threads, three runs (avg/p95 ms): shipping 10.49/12.21, 10.49/12.19, 10.51/12.21
(repeats 10.45/11.80, 10.56/12.20, 10.43/11.78); slice order 10.08/11.23, 10.07/11.25, 10.06/11.33. 0 mismatches.
On idc 0 captures it changes nothing (the existing patch already sorts there).

## Phase C: IDCT, splats, load-hit-store

Already implemented in `h264_vmx.c`:
- rounding (+32) added in-vector (`c32_0`), not in memory before the load;
- 8x8 and 4x4 output rows stored as words (`store_words`, `stvewx`), never wider than the block;
- DC-only blocks splat the DC from a vector load (`idct_dc_add_vmx`), with no scalar → vector trip;
- coefficient clearing matches FFmpeg's C (detected at startup);
- XDK exposes `vsplth/vspltb/vspltw` as intrinsics, so upstream's GCC inline-asm splat workaround does not apply.
No IDCT change was made. A 16-bit IDCT (upstream/FFmpeg AltiVec) would be exact only for conformant ranges. The
current 32-bit one is exact for every input, and the startup selftest relies on that.

Load-hit-store: the new MB kernels have 0–3 stack vector accesses each. The strength hook's scalar bS stores and the
kernel's vector reload remain: one load-hit-store per direction per macroblock.

## Phase D: 16x16 shortcut, CABAC, QPEL/chroma

- Calm 16x16 skip: FFmpeg 1.2's fast path already reduces such macroblocks to `edges == 1`. The strength routine now
  computes only those edges, and the kernel does nothing when every strength is 0. Not ported separately.
- CABAC: see the mapping. Implemented and bit-exact by construction; hardware validation needs a CABAC capture.
  Host 192.168.15.7 currently sends CAVLC (profile 66/100) in every capture.
- QPEL/chroma: MoonX360's own VMX kernels (v0.2.6) were kept. They pass the startup selftest. They were not
  re-benchmarked against upstream's GCC-specific versions.

## Phase E: MPEG-2

MoonX360 already has VMX MPEG-2 IDCT, DC and half-pixel MC (`mpeg2_vmx.cpp`). Upstream's direct 16x16 path (0x2000000)
was not ported: there is no MPEG-2 capture, the offline benchmark replays H.264 only, and the live runner deploys into
the main install folder, which is off-limits. Pending.

## Phase F: threads and integration

- Thread matrix (3/4/5 workers) is measured in every run; 4 stays best (e.g. GTA5 a3: 18.17/15.64/18.03 ms avg).
  Upstream's 6-thread layout serves its frame-threaded AirPlay path and was not adopted.
- `moonlight.ini` `h264_cpu_opt`: 0 Legacy (`XVMX_ALL & ~XVMX_LOOPFILTER`, the previous streaming groups),
  1 Optimized (default: + strength hook + MB deblock + slice order), 2 Experimental (currently = Optimized).
  Logged as `[DECODER] H.264 CPU optimization ...` when the decoder opens. No menu entry was added.
- CABAC patch: opt-in build flag `XDK_ML360_CABAC=1`.

## Correctness

- Startup selftest on console: loop filters 8/8, MB deblock 3000 macroblocks, QPEL/chroma/IDCT: all PASS.
- Every benchmark configuration on every run: 0 frame-hash mismatches against "C full".
- a3 vs a4 frame-hash files byte-identical (GTA5, CJ).
- Host tests: 85 PASS. 6 FAIL, all failing before this work: ui-features, dashboard-navigation, product-flow, latency,
  host-ui, launch-flow. New: lf-strength (PASS); loopfilter fixture updated for the new block (PASS).

## Not done / pending

- Live streaming validation of the Release candidate: needs a session from the console (UI input; XBDM `autoinput`
  is unavailable) in a disposable folder.
- MPEG-2 direct MC, CABAC hardware validation, 1080p captures.
- Per-stage timing (deblock ms, cycles/MB, kernel invocation counters) was not collected. The measured evidence is
  end-to-end decode time with hash checks.

## Build artifacts

| Build | Purpose | moonx360.xex SHA-256 |
|---|---|---|
| `projeto/xdk/build_best_performance` (2026-11-27) | existing baseline | `F3B2ED29113FFD31146523E0A2E1B51EABBF8E2EE9A858A6C49AECA377809A91` |
| `xdk/build_ml360_rc1` | Release candidate (no auto-test hooks; ImageXex dump OK) | `E78CBE97029604D144590161ED4857411B3C390CCE75BA3CC06F03717EF11BBA` |

rc1 launcher `default.xex`: `E4C11FFDB4EED6E266529A0031553BF3EC3F09A70C249C025867B00C493FAD30`.

## Phase 2: CABAC — implemented and validated (offline)

Test streams: `xdk/scripts/make_h264_bench_capture.py` re-encodes the GTA5 720p60 capture with x264 (superfast,
zerolatency, 8 slices, no B-frames, ref 1, single IDR, one-frame VBV), once CABAC (High) and once CAVLC (Main), same
scenes. Entropy mode checked in the PPS with `inspect_h264_bitstream.py`. These are re-encodes, not host captures.

Bench builds `b_nocabac` / `b_cabac` (same sources, `XDK_ML360_CABAC` 0/1), alternating order, "Optimized full"
avg/p95 ms:

| Capture | without | with |
|---|---|---|
| x264 CABAC 720p60 10 Mbps r1 | 16.24/17.42 | 15.67/16.84 |
| r2 | 16.45/17.55 | 15.80/16.95 |
| r3 | 16.45/17.57 | 15.69/16.82 |
| x264 CAVLC control | 13.28/14.53 | 13.47/14.79 (unaffected) |

Frame-hash files are byte-identical between the two builds on both captures. 0 mismatches in every run.
Promoted: `ml360-cabac-inline` is now in the default build (`XDK_ML360_CABAC=0` to build without it).

## Phase 3: offline MPEG-2 benchmark — implemented

`capture-info.txt` `codec=mpeg2` selects MPEG-2 runs with their own reference group; H.264 captures unchanged.
`make_h264_bench_capture.py --codec mpeg2` makes an I/P-only long-GOP MPEG-2 stream (one picture per access unit,
headers attached). The VBV is 4 pictures (the encoder rejects 1).

## Phase 4: MPEG-2 direct 16x16 motion — implemented and validated (offline)

`ml360-mpeg2-direct-mc.patch` + `XBOX_MPEG2_DIRECT`. GTA5 re-encoded as MPEG-2 1080p60 25 Mbps, 600 pictures, two
runs, avg/p95 ms, 0 mismatches against "MPEG-2 C" in all:

| Config | r1 | r2 |
|---|---|---|
| MPEG-2 C, 4 threads | 23.93/30.01 | 24.36/30.39 |
| VMX, 4 threads (and repeat) | 14.81/17.71, 14.42/17.00 | 14.78/17.64, 14.49/17.06 |
| VMX + direct MC, 4 threads (and repeat) | 14.14/16.76, 13.92/16.54 | 14.12/16.91, 13.91/16.48 |
| VMX + direct MC, 6 threads | 10.46/12.63 | 10.58/12.85 |

Promoted through CPU optimization = Optimized (the direct path is requested when the VMX hpel MC is on).
Six MPEG-2 threads are close to the 1080p60 target offline. The streaming default stays 4 (`mpeg2_threads=6` is the
existing opt-in) until a live session shows no audio, input or presentation contention.

## Phase 6: CPU optimization setting — implemented

Settings > Decoder > CPU optimization: Optimized (default) / Legacy decoder (`h264_cpu_opt` 1/0; 2 still parsed).
Shown for H.264 and MPEG-2. English, Spanish, Brazilian Portuguese.

## RC3

`xdk/build_ml360_rc3` (Release, no auto-test hooks): H.264 strength + MB deblock + slice order + CABAC inline,
MPEG-2 direct MC, restart fix. ImageXex dump OK. Host tests: 85 PASS, the 6 pre-existing failures.
- `default.xex` `F727BB9F5599C6499BB4787CA61E5D796BB484E43CDC761617B5AD724FE1FB8D`
- `moonx360.xex` `BA71EFBD523FF55A7F3469BF2F8E9CFF43DE4F6E7432E91B8C9C021BF154838B`

Pending: live streaming validation (needs controller), live MPEG-2 1080p60 with 6 threads, Phase 5 per-stage
profiling, live benchmark runner isolation (Phase 7).

## Restart crash (found during RC1 testing, pre-existing)

"Restart app" (and potentially exit to dashboard) after a stream session intermittently crashed the relaunched title
in `gfx_init` or the splash ("Fatal Crash Intercepted", DashLaunch `lhelper.xex`). Reproduced on v0.2.6
(`dist/MoonX360-v0.2.6`), ui-next `93acbcf` and RC1; cold launches with the same `moonlight.ini` and data were fine.
Not related to the decoder backport or the theme setting.

Fix in `814a61c` (here a separate commit, so it can be reverted alone): `gfx_quiesce_for_launch()` waits for GPU idle and keeps the device lock before `XLaunchNewImage`.
Console (RC2, `xdk/build_ml360_rc2`, launcher SHA-256 `1121ba57e45e87524bfefb2da0cafb1163230f37a4df925d2ae8b642e0f732e3`):
3/3 restarts after stream + theme change succeeded, where every earlier attempt with this sequence crashed. Small
sample; keep testing.

Test note: the launcher reuses an already extracted `updates\runtime\moonx360.xex`. When replacing a build in an
existing folder, delete `updates\runtime\moonx360.xex`, `updates\runtime\root.path` and `updates\journal.json`.
