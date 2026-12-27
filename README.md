<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The c2fx Authors -->

# c2fx

A fixed-point implementation of the Codec 2 3200 bit/s mode, written from the published description; not affiliated with the Codec 2 project.

## Status

Release 1.1.0: the API is stable for all of 1.x. The fixed-point library encodes and decodes 3200 bit/s
frames, and runs on the radios: a DM-1701 (Cortex-M4 at 144 MHz) decodes a 20 ms frame in 8.5 ms on average and
13.6 ms at worst, and a DM-32UV (C-SKY CK803S, `-mdsp -O2`) in 14.7 ms and 18.7 ms. Those are 0.3.0's times;
on the DM-32UV's core, 1.1.0's decoder takes about a quarter fewer instructions, and it has not been timed on a radio. Budget from the figures in
[docs/integration.md](docs/integration.md).

Its decoder follows the reference decoder's background-level rule (quiet frames marked voiced
decode as noise, not as a crackle), plays the first half of a frame voiced or as noise where the reference does, and
keeps one borderline decision from changing the rest of a transmission. See [CHANGELOG.md](CHANGELOG.md), and
[NOTICE](NOTICE) for where the quantizer table values come from.

## The promise, from 1.0.0

[include/c2fx.h](include/c2fx.h) carries this text and is the authority.

- **The frame format never changes.** 8 bytes are one Codec 2 3200 frame.
- **The API declared in `c2fx.h` is source-compatible across 1.x.** The API is exactly the names that header declares.
  Everything in `c2fx_types.h` is private, there only so that `sizeof` works on the three objects.
- **Decoded samples and encoder bits are bit-exact across platforms, and across the patch releases of one minor
  version.** The same frames give the same samples, and the same samples the same frames, in 1.2.0 and 1.2.7, on a
  Cortex-M4, a CK803S and a PC.
- **A minor release may change them**, to improve quality or speed. It then ships new CRCs and says so in
  [CHANGELOG.md](CHANGELOG.md). Samples are not frozen for all of 1.x: that would forbid every quality fix.
- **Object sizes do not grow within 1.x**: at most 412 bytes for `c2fx_dec_t`, 1,064 for `c2fx_enc_t` and 5,392 for
  `c2fx_scratch_t` (4,504 decoder-only), with no alignment above 8. The library fails to compile if a change would
  break this.
- **The DSP seam is covered like the API**: the five functions of [src/dsp/c2fx_dsp.h](src/dsp/c2fx_dsp.h), their
  prototypes and their exact rounding.
- **The source lists are in [c2fx.mk](c2fx.mk)**, by configuration. Its variable names are stable across 1.x; the
  lists may change in a minor release, so include the file and do not copy them.
- Unsuffixed names mean the 3200 bit/s mode, for good. The prefixes `c2fx_` and `C2FX_` are reserved for the library:
  name your own glue otherwise.

Releases before 1.0.0 change freely.

## Known gaps

- **The envelope's sums can wrap on frames speech does not produce.** For some line spectral frequencies that the
  frame format can carry, a bin of the envelope DFT reaches about 1.1 times 2^31 and wraps, and the top few bins of
  that sub-frame come out up to 1.4 dB low. `d17a357c21384815` is such a frame. It is the same in 1.0.x (where the
  addition is a signed overflow, which C leaves undefined; 1.1.0 wraps by definition). Fixing it changes samples.
- **The encoder's pitch misses two of the specification's provisional bars on speech.** Against the reference encoder
  on the four speech files, the pitch index is within 2 on 87.8 % of voiced frames for two of them (bar 90 %), octave
  errors are 4.9 to 5.9 % on three (bar 2 %), and 2.41 % of the frames of one are over 4 dB in the spectral envelope
  (bar 2 %). `make test` reports these figures and does not assert them (`tests/test_model_encoder.c`); what it asserts
  is voicing, energy and that the decoded result is no further from the input than the reference's, by 1 dB. The bars
  are provisional until the owner's blind listening test of the encoder (specification section 10.3), which decides
  whether to retune the pitch tracker or to restate the bars. The encoder's choices can change without touching the
  API or the frame format.
- **C-SKY output is not compared with the host here.** See the stated gap under [Build and test](#build-and-test).
- **Codebook license.** The request for an MIT grant on the quantizer table values is open: [NOTICE](NOTICE).

## Goals

- Bitstream-compatible with the Codec 2 3200 mode as used by M17.
- No floating point, no libm, no heap, and no global variables.
- C99, with all state kept in caller-provided structs.

## Layout

| Path | What it holds |
|---|---|
| `include/c2fx.h` | The public header: the whole API and its rules |
| `include/c2fx_types.h` | Ships with it and must be beside it; private (it only makes `sizeof` work) |
| `c2fx.mk` | The source files of each configuration, for a build that compiles them itself |
| `src/` | Portable fixed-point code |
| `src/dsp/` | This library's own FFT and trigonometry, left out when a host supplies them; `c2fx_dsp.h` declares that seam |
| `src/tables/` | Generated quantizer tables (`c2_3200_tab.c`) |
| `model/` | Floating-point oracle, for the host only, never linked into a product build |
| `tests/` | Host tests |
| `vectors/` | Committed test vectors, and the CRCs for checking a port (`expected_crc.txt`, `expected_enc_crc.txt`) |
| `tools/` | Scripts for vectors, tables, size, and symbol checks |
| `docs/spec/` | Algorithm specification |
| `docs/clean-room.md` | Clean-room roles and the reading log |
| `docs/integration.md` | Integration guide for firmware authors, with measured figures |

## Build and test

GNU make, a C99 compiler, and binutils (`size` and `nm`).

`c2fx.h` states the release it belongs to (`C2FX_VERSION_MAJOR`, `_MINOR`, `_PATCH` and `C2FX_VERSION_STRING`), and
`c2fx_version()` returns that string in a build that compiles `src/c2fx_version.c` as it is. This repository's Makefile
overrides it to name the exact build: it passes `-DC2FX_VERSION` with the exact Git tag (dropping a leading `v`), the
short commit SHA, or `local` when Git metadata is unavailable. Set `C2FX_VERSION` to choose the string yourself.
`make test` checks that the header's version is the one [CHANGELOG.md](CHANGELOG.md) starts with.

```sh
make
make test
make sanitize
make wav
make test-wav
make wavfx
make enc
make encfx
make wavenc
make cross-arm
make cross-csky
make cross-csky CSKY_DSP=1
```

`make` writes `build/host/libc2fx.a`. `make test` builds that archive and runs the host tests. `make sanitize` runs the same tests with `-fsanitize=address,undefined`. `make wav` builds `build/c2m_dec` and writes 8 kHz mono PCM under `build/wav/` for each committed vector bitstream. `make wavfx` builds `build/c2fx_dec` and writes the same bitstreams, decoded by the fixed-point decoder, under `build/wavfx/`. Run it by hand as `build/c2fx_dec <in.c2> <out.pcm>`: the output is int16 little-endian, 8 kHz, mono. `make enc` builds `build/c2m_enc` and runs it on each test voice and signal file, writing `build/enc/<set>.c2`. Run it by hand as `build/c2m_enc <in.pcm> <out.c2>`: the input is int16 little-endian, 8 kHz, mono, a whole number of 160-sample frames.

`make encfx` builds `build/c2fx_enc` and writes the fixed-point bitstreams to
`build/encfx/`. Run `build/c2fx_enc <in.pcm> <out.c2>` with the same PCM and raw
bitstream formats as the model. `make wavenc` decodes those bitstreams with
the fixed-point decoder and writes WAVs to `build/wavenc/`.

`make C2FX_NO_ENCODER=1` builds a decoder-only archive in
`build/host-decoder/`. Set `C2FX_NO_ENCODER=1` on a cross build to get an
archive in the corresponding `-decoder` directory. Compile applications
against these archives with `-DC2FX_NO_ENCODER`.

To compile the sources in a build of your own, include [c2fx.mk](c2fx.mk): it lists the files of the decoder, the
encoder and the library's own DSP kernels. This Makefile builds from the same lists, and `make test` checks that
every source file is in one of them.

`make archive EXTERNAL_DSP=1` writes `build/host-external-dsp/libc2fx.a`.
Link it with implementations of the five hooks in [c2fx_dsp.h](src/dsp/c2fx_dsp.h).
Such a build leaves out the three files of `C2FX_SRCS_DSP` and nothing else: `src/dsp/c2fx_exp2_tab.c` stays in,
because the envelope reads that table directly.
`make test-external-dsp` checks the archive's symbols and compares the decoded
PCM and vector CRCs. The "external" kernels in that test are the library's own three files compiled a second time, so
it proves the link seam and the build, not a second implementation. Its last step shows that the CRCs do catch a
kernel that rounds differently: with a cosine one count off on one of its 1,024 table intervals
(`tests/dsp_wrong_cos.c`) they must come out different.

`make test-wav` writes both WAV sets and checks them with `tools/check_wav.py` (Python 3, standard library): 8 kHz mono
16-bit, 160 samples per frame, and the float model's level within 0.5 dB of the fixed-point decoder's.

`-DC2FX_MULSHR16_SPLIT` forces the two-product form of the Q15 multiply on a core where the build would pick the
64-bit one (Cortex-M and 64-bit hosts). The output is identical; see `src/dsp/c2fx_fxp.h`. To run the host suite that
way: `make test BUILD=build/split EXTRA_CFLAGS=-DC2FX_MULSHR16_SPLIT`.

`make crc` refreshes the bench CRCs: [the decoder's](vectors/expected_crc.txt) and
[the encoder's](vectors/expected_enc_crc.txt). After that build, `build/c2fx_crc <file.c2>...` prints the basename,
frame count, and CRC-32 of the decoded little-endian PCM for each file, and `build/c2fx_crc --encode <file.pcm>...`
prints the same for the frames the encoder gives for each PCM file.

`make cross-arm` writes `build/arm/libc2fx.a` for Cortex-M4, Thumb, soft-float (`-mcpu=cortex-m4 -mthumb -mfloat-abi=soft -Os -ffreestanding -fbuiltin -ffunction-sections -fdata-sections`). `make cross-csky` writes `build/csky/libc2fx.a` for CK803S (`-mcpu=ck803s -Os -ffreestanding -fbuiltin -ffunction-sections -fdata-sections`). `make cross-csky CSKY_DSP=1` writes `build/csky-dsp/libc2fx.a`, built with `-mdsp -O2` in place of `-Os`. `-ffreestanding` lets a bare toolchain with no C library build the archive (the library includes only `stdint.h` and `stddef.h`), and `-fbuiltin` keeps the generated code what it was without the pair.

**Which build on C-SKY.** Use `CSKY_DSP=1` on a CK803S that has the HI/LO multiply unit, as the DM-32UV's does. Without
`-mdsp` the compiler turns every 32x32 to 64 multiply into a call to `__muldi3`, about 46 % of all instructions the
codec executes. With `-mdsp -O2`, measured on 0.2.1, a frame takes 0.52 M instructions to encode (from 1.56 M) and
1.18 M to decode (from 2.40 M), bit-identical on 196 test frames, for about 8.5 KB more flash in RadioFoundry's
image (8.8 KB on the whole archive). 1.1.0 decodes in about a quarter less than that. The condition: HI and
LO are not saved across a context switch, so put `-mdsp` on c2fx's objects only and call c2fx from one task. The plain
build is for a core without the unit, or where the flash matters more. [docs/integration.md](docs/integration.md) has
the rule in full.

**Stated gap.** CI builds both C-SKY archives, holds each to its size budget, checks them for floating-point
references and checks that the `-mdsp` build has no `__muldi3` call left. It does not run them: comparing C-SKY
output with the host needs an instruction-level simulator, which is not in this repository yet
([issue #37](https://github.com/pskillen/c2fx/issues/37)). The bit-identical figure above is RadioFoundry's, from its
own simulator.

`ARM_PREFIX` and `CSKY_PREFIX` override the cross tool prefixes. Each prefix is the tool name stem including the trailing hyphen; the defaults are `arm-none-eabi-` and `csky-elf-` from `PATH`. To use an install tree instead, pass the path through the tool name, for example `make cross-arm ARM_PREFIX=$HOME/opt/arm-gnu-toolchain-13.3.rel1-x86_64-arm-none-eabi/bin/arm-none-eabi-`.

```sh
tools/size_report.sh arm
tools/check_no_float.sh build/arm "${ARM_PREFIX}"
tools/size_report.sh csky
tools/check_no_float.sh build/csky "${CSKY_PREFIX}"
tools/size_report.sh csky-dsp
tools/check_no_float.sh build/csky-dsp "${CSKY_PREFIX}"
tools/check_csky_dsp.sh build/csky-dsp "${CSKY_PREFIX}"
```

`size_report.sh` prints the text-plus-data size of each object and exits non-zero when a budget in `tools/budgets.txt` is exceeded. Pass a cross `size` as the second argument when the host `size` cannot read the objects. `check_no_float.sh` exits non-zero when an object has an undefined symbol that is not defined elsewhere in the build and not listed in `tools/allowed_undefined.txt`. `check_csky_dsp.sh` exits non-zero when an object of the `-mdsp` build still calls `__muldi3`, which would mean the multiply unit is not being used.

## Library API

[docs/integration.md](docs/integration.md) is the guide for firmware authors: the calling rules, memory, the C-SKY
multiply unit, optimization levels, and figures measured on real radios.

Allocate a state object and a `c2fx_scratch_t` using the declarations in
[the public header](include/c2fx.h), which states every calling rule.
Initialize a decoder with `c2fx_dec_init` (a zero-filled object is also a
valid start) and call `c2fx_decode` for each 8-byte frame to produce
160 PCM samples. Pass a null bitstream pointer for a lost frame. At the end
of a transmission call `c2fx_dec_flush` for the last 10 ms, which is still
inside the decoder; it also readies the decoder for the next transmission.

Initialize an encoder with `c2fx_enc_init` and call `c2fx_encode` for each
160-sample PCM frame. The first call produces an encoded silence frame.
Subsequent calls return the delayed bitstream, one frame (160 samples)
behind the input. For a file, omit the startup frame and send a zero-filled
frame after the last input to drain the final bitstream frame. Encoder and
decoder calls made from one task can reuse the same scratch object, which is clobbered on each call.

## License

[MIT](LICENSE). [NOTICE](NOTICE) records the origin of the quantizer tables in `src/tables/c2_3200_tab.c`.
