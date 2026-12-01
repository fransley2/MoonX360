# Third-party notices

MoonX360 incorporates and adapts third-party source. Existing copyright notices
and license texts remain authoritative. This inventory identifies the source
copies inspected on 2026-10-30; it does not assert authenticated upstream commits
or independent authorship of local adaptations. See
[dependency provenance and build boundaries](docs/DEPENDENCIES.md).

| Component | License evidence retained in this publication |
| --- | --- |
| MoonX360 / Xenonlight-derived application and platform code | [Root GPLv3 text](LICENSE). Preserve upstream notices in shared code; renaming the application does not remove attribution. |
| Moonlight common C | [GPLv3 text](xdk/deps/moonlight-common-c/LICENSE.txt); [upstream project](https://github.com/moonlight-stream/moonlight-common-c). No exact revision verified. |
| ENet | MIT; Copyright (c) 2002-2020 Lee Salzman. [Full notice](xdk/deps/moonlight-common-c/enet/LICENSE); [Moonlight ENet fork](https://github.com/cgutman/enet). |
| nanors, including its retained `deps/obl` sources | MIT; Copyright (c) 2021 Joseph Calderon. [Full notice](xdk/deps/moonlight-common-c/nanors/LICENSE); [project](https://github.com/sleepybishop/nanors). No separate license file was found inside `deps/obl`; preserve the enclosing license and do not infer a separate OBL revision or provenance. |
| Mbed TLS 2.16.12 | [License selector](xdk/deps/mbedtls-2.16.12/LICENSE): Apache-2.0 OR GPL-2.0-or-later unless a file says otherwise. Both [Apache 2.0](xdk/deps/mbedtls-2.16.12/apache-2.0.txt) and [GPLv2](xdk/deps/mbedtls-2.16.12/gpl-2.0.txt) are retained. |
| Opus 1.5.2 | BSD-style redistribution terms and patent references in [COPYING](xdk/deps/opus-1.5.2/COPYING), with [AUTHORS](xdk/deps/opus-1.5.2/AUTHORS) and per-file notices. Copyright holders include Xiph.Org, Skype Limited, Octasic, Jean-Marc Valin, Timothy B. Terriberry, CSIRO, Gregory Maxwell, Mark Borgerding, Erik de Castro Lopo, Mozilla, and Amazon. |
| FFmpeg 1.2.12 as adapted by XBMC-360 | [License inventory](xdk/deps/XBMC-360/libraries/ffmpeg/LICENSE); [LGPL 2.1](xdk/deps/XBMC-360/libraries/ffmpeg/COPYING.LGPLv2.1), [LGPLv3](xdk/deps/XBMC-360/libraries/ffmpeg/COPYING.LGPLv3), [GPLv2](xdk/deps/XBMC-360/libraries/ffmpeg/COPYING.GPLv2), and [GPLv3](xdk/deps/XBMC-360/libraries/ffmpeg/COPYING.GPLv3). Most files are LGPL-2.1-or-later; some retained files have other or GPL terms. Keep per-file notices and [CREDITS](xdk/deps/XBMC-360/libraries/ffmpeg/CREDITS). |
| pthreads-win32 / Xbox adaptations within FFmpeg | [COPYING](xdk/deps/XBMC-360/libraries/ffmpeg/vcproj/external/pthreads/COPYING) describes LGPL 2.1; source headers also contain LGPL version 2-or-later wording. Preserve these notices and [CONTRIBUTORS](xdk/deps/XBMC-360/libraries/ffmpeg/vcproj/external/pthreads/CONTRIBUTORS). Copyrights include John E. Bossom, pthreads-win32 contributors, and Ross P. Johnson for the COPYING document. The LGPL 2.1 full text is retained at FFmpeg's root. |
| zlib 1.2.5 retained under FFmpeg `vcproj/external/zlib` | zlib license; Jean-loup Gailly and Mark Adler. Preserve [README](xdk/deps/XBMC-360/libraries/ffmpeg/vcproj/external/zlib/README), [zlib.h](xdk/deps/XBMC-360/libraries/ffmpeg/vcproj/external/zlib/zlib.h), and file notices. The unrelated contrib examples and their binary/help fixtures are excluded from publication. |
| MSVC-compatible `stdint.h` and `inttypes.h` in FFmpeg's external includes | Alexander Chemeris, 2006-2008 / 2006. Explicit permissive redistribution conditions are embedded in [stdint.h](xdk/deps/XBMC-360/libraries/ffmpeg/vcproj/external/include/stdint.h) and [inttypes.h](xdk/deps/XBMC-360/libraries/ffmpeg/vcproj/external/include/inttypes.h). Preserve the actual text rather than substituting a generic BSD notice. |
| `dxva2api.h` in FFmpeg's external includes | LGPL-2.1-or-later file notice; Geoffroy Couprie and Laurent Aimar. [Source notice](xdk/deps/XBMC-360/libraries/ffmpeg/vcproj/external/include/dxva2api.h). |
| stb image, image-write, and TrueType code | Each header offers MIT or public-domain/Unlicense alternatives; preserve its embedded notices: [stb_image.h](third_party/stb/stb_image.h), [stb_image_write.h](third_party/stb/stb_image_write.h), [stb_truetype.h](third_party/stb/stb_truetype.h). |
| Monocypher 4.0.3 (Ed25519) | Dual-licensed `BSD-2-Clause OR CC0-1.0`; Copyright (c) 2017-2019 Loup Vaillant. [Full notice](third_party/monocypher/LICENCE.md) and embedded file headers in [monocypher-ed25519.h](third_party/monocypher/monocypher-ed25519.h), [monocypher-ed25519.c](third_party/monocypher/monocypher-ed25519.c), [monocypher.h](third_party/monocypher/monocypher.h), [monocypher.c](third_party/monocypher/monocypher.c). |
| Inter fonts | SIL Open Font License 1.1; Copyright (c) 2016 The Inter Project Authors. [Full notice and license](assets/fonts/Inter-LICENSE.txt). |

The tables are an index, not replacements for the linked license texts. License
terms in individual files, including ancillary source not linked into the
dashboard executable, continue to apply. Keep all retained third-party notices
with source distributions and provide the notices required by the selected
licenses with binary distributions. Modified third-party sources must remain
identified as modified; the Xbox adaptation scripts and source snapshot document
those changes without asserting an unverified original commit.

Microsoft's Xbox 360 SDK is an external proprietary build prerequisite and is
not licensed by this project. SDK headers, libraries, CRT copies, and tools must
not be bundled on the strength of the licenses above. The identified
`vcproj/external/pthreads/need_errno.h` Microsoft CRT fallback must be excluded;
the pthreads license does not establish permission to redistribute that file.
Microsoft names appearing in patent references or API documentation are not
themselves evidence that the containing open-source file is proprietary.

Providing dependency source and these notices does not alone settle the rights
to distribute an SDK-linked executable. Review the actual SDK terms and the
GPL's applicable linking/System Library provisions for that distribution.
See the [GNU GPLv3 text](https://www.gnu.org/licenses/gpl.en.html) and
[GNU license FAQ](https://www.gnu.org/licenses/gpl-faq.en.html).

## Optional Multiplex360 VMX experiment

`xdk/ffmpeg_xbox/multiplex_qpel.c` and `multiplex_chroma.c` adapt only the
pixel kernels from HG-ERIK/multiplex360, commit
`bda33b8602b9a0b9869effdd5cd7c0fadcb34216`:
`external/ffmpeg360/libavcodec/xbox360/h264_qpel_xb.c` and
`h264_chroma_xb.c`. The repository supplies GPL-3.0; see this project's GPL-3.0
LICENSE and <https://github.com/HG-ERIK/multiplex360/tree/bda33b8602b9a0b9869effdd5cd7c0fadcb34216>.
The modified files identify their origin and changes. No FFmpeg 0.7 context,
initialization, threading or complete decoder is imported. These routines are
compiled only with `XDK_VMX_AB_EXPERIMENT=1` and remain offline benchmark
candidates; they are not installed in streaming dispatch tables.

## Optional `t240.xex` / 240p CRT Ecosystem Interoperability Notes

MoonX360's optional CRT Retro support was designed alongside technical
reference inspection of:

- <https://github.com/Tupapa2712/xbox360-240p-plugin> (GNU AGPLv3)
- <https://github.com/danibiker/Salvia> (GNU AGPLv3)

Because MoonX360 is licensed under GNU GPLv3 and those reference projects are
licensed under GNU AGPLv3, **no AGPLv3 source code was copied into MoonX360**:

- External `t240.xex` support in `xdk/src/crt_output_bridge.h/.cpp` and
  `src/crt_output.h` implements a clean-room client of the documented `S240` v3
  in-memory beacon struct (`magic = 0x53323430`, `version = 3`) in `.data`.
- MoonX360 does not embed kernel hooks, direct Xenos MMIO register writes, or
  bundled copies of `t240.xex`. The user installs and updates any external
  DashLaunch plugin independently.
- `ps_yuv_sharp_bilinear_src` in `xdk/src/gfx_xdk.cpp` is an original
  single-pass Direct3D 9 HLSL YUV sharp-bilinear pixel shader written directly
  for MoonX360's 3-plane Y/U/V texture pipeline.

## CRT Retro 2.0, MiSTerCast & Frame Pacing Research References

Technical architecture research for CRT Retro 2.0 (`src/crt_resolutions.h`,
`src/video_viewport.h`, `src/frame_pacing.h`, `tools/crt_video_modes_probe/`,
`tools/crt_host_companion/`, and `tools/retro_transport_proto/`) consulted the
following external repositories strictly for architectural and protocol analysis:

- `iequalshane/MiSTerCast` (<https://github.com/iequalshane/MiSTerCast>) —
  GitHub repository license metadata: `NONE/UNSPECIFIED` (`Library/MiSTerCastLib/renderer_nogpu.h`
  carries an individual `BSD-3-Clause` file header).
- `psakhis/Groovy_MiSTer` (<https://github.com/psakhis/Groovy_MiSTer>) —
  GNU `GPL-2.0` (only) (`GPL-2.0` is incompatible with combining code directly
  into a `GPL-3.0` work without `-or-later`).
- `antonioginer/switchres` (<https://github.com/antonioginer/switchres>) —
  GitHub repository license metadata: `NONE/UNSPECIFIED`.
- `libretro/RetroArch` (<https://github.com/libretro/RetroArch>) —
  GNU `GPL-3.0`.

Clean-room compliance boundary:

- **Zero source code was copied** from `MiSTerCast`, `Groovy_MiSTer`,
  `switchres`, or `RetroArch` into MoonX360, `tools/crt_host_companion/`, or
  `tools/retro_transport_proto/`.
- `tools/crt_host_companion/crt_host_companion.py` uses only Python 3 standard
  library modules + Win32 `ctypes` display APIs and generates standard
  configuration snippets; if the user invokes the optional `switchres` command,
  it runs an externally user-installed `switchres` executable as a subprocess.
- `tools/retro_transport_proto/retro_proto.h` implements an original
  clean-room RGB565 converter, 16x16 dirty-tile scanner, hash-table LZ77 codec,
  and CRC32 UDP framing solely as an offline research benchmark (not linked into
  MoonX360).

## Experimental MPEG-2 backend

`xdk/ffmpeg_xbox/mpeg2_idct_vmx.h` adapts Moonlight360's IDCT and
mismatch-aware DC kernels in `patches/ffmpeg-xenon-vmx128.patch`
(LGPL-2.1-or-later) to the Xbox 360 XDK. MPEG-2 negotiation and passthrough
changes to Moonlight common C follow its `moonlight-common-c-legacy-codecs.patch`
(GPLv3). [Moonlight360 reference source](https://github.com/everythings-gonna-be-alright/moonlight360/tree/184a29f5eb877a1593124c8bd1e588f6323870a3)

## H.264 decoder optimizations from Moonlight360 v0.5.0

`xdk/ffmpeg_xbox/h264_mb_deblock.h` adapts the per-macroblock deblocking kernels of
Moonlight360 v0.5.0 (`libavcodec/ppc/h264_xenon_deblock.h` and `h264_xenon_vmx.h` in
`patches/ffmpeg-xenon-vmx128.patch`, commit `867d9d0a13625e6dbd7fd1161c4272af54b3eefb`,
LGPL-2.1-or-later as part of FFmpeg) from GCC AltiVec to XDK intrinsics.
`xdk/patches/ml360-largest-first-all.patch` and `xdk/patches/ml360-cabac-inline.patch`
follow the same patch's largest-slice-first scheduling and CABAC register changes.
`xdk/ffmpeg_xbox/h264_lf_tables.h` copies FFmpeg's deblocking tables (LGPL-2.1-or-later).
Details: `docs/MOONLIGHT360_V050_BACKPORT.md`.
[Moonlight360 v0.5.0](https://github.com/everythings-gonna-be-alright/moonlight360/tree/2d3ee96dfd4f2c312a27949adc1f2c16d3130dc0)

## MPEG-2 decoder optimizations from Moonlight360 v0.6.1

`xdk/patches/ml361-mpeg2-reader.patch` adapts the inter coefficient table reader and the local bit reader of
Moonlight360 commit `af533bc155ed67dbaa5f74567f0d7141a26e8db4` (`libavcodec/mpeg12dec.c` in
`patches/ffmpeg-xenon-vmx128.patch`, LGPL-2.1-or-later as part of FFmpeg) to FFmpeg 1.2.12's `mpeg12.c`.
The small-input IDCT passes in `xdk/ffmpeg_xbox/mpeg2_idct_vmx.h` and the vector block clearing in
`xdk/ffmpeg_xbox/mpeg2_vmx.cpp` follow the same commit's `ppc/mpeg_xenon_vmx.h` and `ppc/blockdsp.c`.
Details: `docs/PERF_ML360_V061_20261130.md`.
[Moonlight360 v0.6.1](https://github.com/everythings-gonna-be-alright/moonlight360/tree/160d93fc0f16f5f2c119761be597c13cf6ae70a0)

## QR Code generator library (Project Nayuki)

`third_party/qrcodegen/qrcodegen.c` and `qrcodegen.h`, v1.8.0, unchanged, MIT License
(`third_party/qrcodegen/LICENSE.txt`). Used to draw the "Type on your phone" QR code.
[Source](https://github.com/nayuki/QR-Code-generator/tree/v1.8.0/c)
