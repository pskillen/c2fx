<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The c2fx Authors -->

# Changelog

Versions are bare SemVer tags. The bitstream format is Codec 2 3200 throughout and has not changed.

## 1.1.0 (2026-12-27)

A faster decoder. **Some decoded samples change**, and with them nine of the decoder's CRCs in
`vectors/expected_crc.txt`. The encoder's bits, the frame format, the API and the object sizes are 1.0.1's.

- **About a quarter fewer instructions per decode.** The envelope's 512-point DFT now works bins b and 256 - b out
  together, so it rotates and multiplies half as much. In an instruction-level simulator of the DM-32UV's core
  (`-mdsp -O2`, GCC 14.2): 1,205,688 to 884,075 (26.7 % fewer) on RadioFoundry's bench frame, and 1,229,047 to
  907,946 (26.1 % fewer) on the mean of 12 speech frames. Not yet measured on a radio.
- **How much the samples move:** by at most 2 counts over the committed vectors (4,288 of 361,600 samples, 94.7 dB
  against 1.0.1), and by at most 3 over the files of `tests/data` encoded and decoded (4,782 of 361,600, 94.0 dB).
  The figures of the decoder's quality test (`tests/test_fx_decode.c`) move by 0.05 dB at most.
- **Flash, decoder:** Cortex-M4 `-Os` 7,640 to 7,820 B (GCC 13.3), CK803S `-Os` 9,114 to 9,160 B, CK803S `-mdsp -O2` 13,156 to
  13,284 B.
- **Stack:** `c2fx_decode` needs about 450 bytes on Cortex-M4, from about 440.
- **The promise** now says a minor release may change samples and bits to improve quality *or speed*.
- **A limit found while proving the new code, and not changed:** some frames that speech does not produce (random
  bits can) give envelope sums past 32 bits, which wrap. 1.0.x does the same. See "Known gaps" in the README.

## 1.0.1 (2026-12-17)

Attribution only. The code, the decoded samples, the encoder's bits, the sizes and the CRCs in `vectors/` are
1.0.0's.

- **The quantizer table values** are now credited to the Codec 2 algorithm description, which publishes them in its
  Appendix A under CC BY 4.0 ([drowe67/codec2#82](https://github.com/drowe67/codec2/pull/82)). David Rowe pointed to
  it in answer to the request at [drowe67/codec2#81](https://github.com/drowe67/codec2/issues/81). All 320 values
  were checked against the document and are identical. `NOTICE` gives the attribution and says that the Codec 2
  project does not endorse c2fx.

## 1.0.0 (2026-12-06)

The first stable release. The code is 1.0.0-rc.1's, and so 0.3.0's: the decoded samples, the encoder's bits, the
sizes and the CRCs in `vectors/` are unchanged. The promise in `include/c2fx.h` and the README now binds for all
of 1.x.

- rc.1 was used on air on a DM-1701 and a DM-32UV with nothing new found.
- **The quantizer table values.** They come from Codec 2 (LGPL-2.1) as interoperability data, credited in `NOTICE`.
  An MIT grant for them was asked of the Codec 2 authors
  ([drowe67/codec2#81](https://github.com/drowe67/codec2/issues/81)) and has had no answer. This release goes ahead
  on the maintainer's own assessment, said so on that request, and keeps it open. If the Codec 2 authors want the
  values handled differently, a 1.x release will do it.

## 1.0.0-rc.1 (2026-12-01)

The API freeze, on trial. The code is 0.3.0's: the decoded samples, the encoder's bits, the sizes and the CRCs in
`vectors/` are unchanged. What changes is the promise in `include/c2fx.h` and the README, which this candidate is meant
to keep as 1.0.0 will. If trial on air finds a fault, the next candidate may still change anything, and says what here.

- **Measured on both radios** (0.3.0, the same decoder), now in `docs/integration.md`: on the DM-1701 at 144 MHz,
  8.5 ms a frame on average and 13.6 ms at worst; on the DM-32UV (`-mdsp -O2`), 14.7 ms and 18.7 ms. Both radios and a
  PC give the same decoder CRC and encoded frame on RadioFoundry's bench stream: the first evidence on targets that
  the samples and bits are the same on a Cortex-M4, a CK803S and x86.
- 1.0.0 follows once this candidate has been used on air with nothing new found.

## 0.3.0 (2026-12-01)

### Decoder

- **Background-level rule** (specification section 7.1). A voiced harmonic weaker than the tracked background level now
  takes a random phase, as the reference decoder does. Quiet frames that the encoder marks voiced decode as noise
  instead of a low pulse train, which was heard on air as a crackle under and between words.
- **The first half of a frame follows the reference decoder** (specification sections 3.1 and 4, revision 7). It is
  voiced only when bit 0 is set and either bit 1 is set or the previous frame's second half was voiced; an unvoiced
  first half is synthesized as the reference does it, as 80 harmonics 50 Hz apart, whatever pitch the frame carries;
  and in a (1,0) frame after a voiced one it keeps the previous frame's pitch. Before, c2fx played the first half from
  bit 0 alone at the frame's own pitch, so fricatives and the frames around a voiced stretch had a pitched first
  10 ms where the reference has noise: 279 of the 1,260 frames of the speech vectors (22 %).
- **One random draw per harmonic, always** (specification section 11.1). Each harmonic steps the noise generator
  whether or not it uses the draw. Before, one borderline comparison against the background level shifted every
  later random phase of the transmission; now it changes that harmonic for 10 ms. A rounding difference, an
  integrator's own DSP kernel that is one count off, or a later fix therefore stays local, and a frame-by-frame diff
  of two decodes means something.
- **The decoded samples change; the bitstream does not.** The same 8 bytes still mean the same frame, and the encoder
  is untouched. **Every CRC in `vectors/expected_crc.txt` is new.** An integrator who pins decoder output (a bench
  CRC, a seam test) must take the new values. They change once, for all three changes above.
- The decoder state, the scratch area and the API are unchanged in size and shape (`c2fx_dec_t` is still 412 bytes
  on the targets: the new estimate sits in what was padding). Flash: about +0.3 KB for the background rule, and
  another 14 bytes on the DM-32UV `-Os` build (2 fewer on Cortex-M4) for the rest.
- A lost frame does not move the background estimate, and the estimate survives the return to start-up state after a
  long loss.

### API, settled before the 1.0 freeze

None of this changes the samples of a decoder that was initialized: `make crc` gives the same file before and after.

- **The 1.x promise is written down**, in `include/c2fx.h` and the README: the frame format never changes; the API in
  `c2fx.h` is source-compatible across 1.x; samples and encoder bits are bit-exact across platforms and across the
  patch releases of one minor version, and a minor release may change them with new CRCs and a changelog line; object
  sizes do not grow within 1.x; the DSP seam and the variable names of the new `c2fx.mk` are covered.
- **`c2fx_dec_flush`**, new: the end of a stream. It plays the 10 ms still inside the decoder (80 samples, then 80
  zeros) and readies it for the next stream, keeping the background level. Until now that tail could only be reached
  by five lost frames.
- **`C2FX_VERSION_MAJOR`, `_MINOR`, `_PATCH` and `C2FX_VERSION_STRING`** in `c2fx.h`. `c2fx_version()` returns the
  header's string when nobody passes `-DC2FX_VERSION` (it returned `"local"`); the override stays.
- **`extern "C"`** in the header: a C++ firmware links.
- **A zero-filled decoder state is a valid start-up state**, as the encoder's already was. Before, a decoder whose
  `c2fx_dec_init` was forgotten ran with a noise generator stuck at zero and played noise as a pulse train for good.
  The stored indices are masked where they are read back, so an overwritten state cannot index outside a table.
- **Private names renamed.** The macros and helper types that `c2fx_types.h` has to spell are now `C2FX_PRIV_*` and
  `c2fx_priv_*`. The API is exactly the names declared in `c2fx.h`; the prefixes `c2fx_` and `C2FX_` are reserved for
  the library. Code that used only the documented names is unaffected. `C2FX_BITS_BYTES` keeps its name.
- **The calling contract is in the header**: initialization, null pointers, alignment, one call at a time per object,
  scratch not kept between calls, the output range, the lost-frame sequence, the delays, stack, and that
  `C2FX_NO_ENCODER` must match in every file. A stale comment about a `C2FX_CSKY_HILO` macro, which never existed, is
  gone.
- **`c2fx.mk`**: the source files by configuration, for builds that compile them themselves. An external-DSP build
  still needs `src/dsp/c2fx_exp2_tab.c`, which the documents did not say.
- Unsuffixed names mean the 3200 bit/s mode for good; another mode would get suffixed names.
- Flash: the decoder is 74 bytes smaller on Cortex-M4 and 50 on the DM-32UV `-Os` build than before these changes,
  with the flush included.

### Build and documentation

- `make cross-csky CSKY_DSP=1` now builds with `-mdsp -O2` (it was `-Os` with the DSP assembler flag): the speed
  build for a CK803S with the HI/LO multiply unit. CI builds it, holds it to its own size budget (28 KB; the `-Os`
  build keeps 20 KB) and checks that no `__muldi3` call is left. CI does not run C-SKY code yet.
- `docs/integration.md`: an integration guide for firmware authors, with the figures measured on the DM-32UV and
  the DM-1701 at 0.2.1.
- Tests hardened before the API freeze; `make test-wav`; the `C2FX_MULSHR16_SPLIT` build option documented.
- **An encoder port check.** `vectors/expected_enc_crc.txt` holds a CRC-32 of the frames the encoder gives for each
  test PCM file, and `build/c2fx_crc --encode` prints it, so an integrator can prove `c2fx_encode` on the target as
  `expected_crc.txt` proves `c2fx_decode`. `make crc` writes both files and `make test` checks both.
- Tests that could not fail now can: the robustness test asserts that -32768 is never written (it checked that an
  `int16_t` was within the range of `int16_t`), passes lost frames among its random ones and requires the same samples
  from a second decoder on a garbage-filled scratch; `make test-external-dsp` shows that a cosine kernel one count
  off changes the CRCs. New tests for the contracts the header states: a scratch object shared by two decoders and an
  encoder, the lost-frame sequence and its levels, a run of 600 lost frames, and a caller built with
  `C2FX_NO_ENCODER` against a library built without it. The sanitizer run does the same million decodes as before,
  as 500,000 calls through each of two decoders.
- The four things the code needs beyond ISO C99 (a 32-bit `int`, two's complement, an arithmetic right shift, a
  wrapping unsigned-to-signed conversion) are checked at compile time and listed in the integration guide.
- The cross builds use `-ffreestanding -fbuiltin`, so a C-SKY or Arm toolchain with no C library builds the archive.
  The generated code is byte for byte what it was.
- `NOTICE`: the request for an MIT grant on the quantizer table values is open (drowe67/codec2#81).
- README: known gaps (the encoder misses the specification's provisional pitch bars on speech; nothing newer than
  0.2.1 has run on C-SKY), and corrections. Integration guide: do not call `c2fx_dec_init` at each reception, the
  delays added up, what the library needs at link time, that 72 MHz does not keep up on the DM-1701.

### Specification

- Revision 6: the rule and its constants, measured from the reference decoder's output
  (`tools/blackbox/x20_background_level.py`). Open question 5 is closed.
- Revision 7: the first half of a frame is voiced when bit 0 is set and either bit 1 is set or the previous frame's
  second half was voiced (revision 6 said "only when both bits are set", which is wrong for a (1,0) frame after a
  voiced one), with its pitch in every case; measured by equality of samples on every frame of the committed vectors
  (`tools/blackbox/x22_subframe_a.py`). Open questions 1 and 2 are closed. Section 9 (lost frames) is rewritten as
  built, and a new section 11 lists the choices of c2fx's own that fix its decoded samples.

## 0.2.1

- Decoder about 28 % faster (1.29 M to 0.92 M cycles per frame on a Cortex-M4 simulator at `-O2`), bit-identical
  output.

## 0.2.0 and earlier

- See the Git history: the fixed-point decoder, then the encoder.
