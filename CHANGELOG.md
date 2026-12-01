<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The c2fx Authors -->

# Changelog

Versions are bare SemVer tags. The bitstream format is Codec 2 3200 throughout and has not changed.

## 0.3.0 (unreleased)

### Decoder

- **Background-level rule** (specification section 7.1). A voiced harmonic weaker than the tracked background level now
  takes a random phase, as the reference decoder does. Quiet frames that the encoder marks voiced decode as noise
  instead of a low pulse train, which was heard on air as a crackle under and between words.
- **The decoded samples change; the bitstream does not.** The same 8 bytes still mean the same frame, and the encoder
  is untouched. Every CRC in `vectors/expected_crc.txt` is new except `noise_xorshift.c2`. An integrator who pins
  decoder output (a bench CRC, a seam test) must take the new values.
- The decoder state, the scratch area and the API are unchanged in size and shape (`c2fx_dec_t` is still 412 bytes
  on the targets: the new estimate sits in what was padding). Flash: about +0.3 KB.
- A lost frame does not move the background estimate, and the estimate survives the return to start-up state after a
  long loss.

### Build and documentation

- `make cross-csky CSKY_DSP=1` now builds with `-mdsp -O2` (it was `-Os` with the DSP assembler flag): the speed
  build for a CK803S with the HI/LO multiply unit. CI builds it, holds it to its own size budget (28 KB; the `-Os`
  build keeps 20 KB) and checks that no `__muldi3` call is left. CI does not run C-SKY code yet.
- `docs/integration.md`: an integration guide for firmware authors, with the figures measured on the DM-32UV and
  the DM-1701 at 0.2.1.
- Tests hardened before the API freeze; `make test-wav`; the `C2FX_MULSHR16_SPLIT` build option documented.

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
