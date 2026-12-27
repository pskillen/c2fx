<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The c2fx Authors -->

# Clean room

c2fx is original work under the MIT license. The implementation does not derive from the Codec 2 project's LGPL sources. The quantizer table values in `src/tables/c2_3200_tab.c` are interoperability data and are the only source whose numeric content has that origin. The same values are published in the Codec 2 algorithm description under CC BY 4.0, and c2fx uses them under that license. [NOTICE](../NOTICE) gives the attribution.

Four roles keep the people who read restricted material away from the people who write code. Restricted material is closed to the writers, not to the project: a separately briefed source reader may open it and hand back facts ([the reading room](#the-reading-room)). An agent that has read restricted source never implements. An implementer is a fresh session, and its brief cites this repository's specification and files, not upstream source.

## Roles

| Role | May read | May run | Writes | Does not |
|---|---|---|---|---|
| Spec writer | Published descriptions: the Codec 2 paper read as a document, with nothing copied from its text, figures, or listings; Rowe's 1997 thesis on harmonic sinusoidal coding; rowetel.com posts; McAulay and Quatieri; Kabal and Ramachandran; textbook LPC; the upstream README, file listing, and license; upstream codebook data files, as numbers | Upstream tools as black boxes (`c2enc`, `c2dec`, `c2sim`), fed with inputs and bit patterns made for the test | `docs/spec/c2-3200.md`: prose, formulas, constants, the bit layout, and tables stated as facts. Rows in the reading log | Upstream `.c` and `.h` files, Codec2-mod, the Rust crate, the dm32-m17 codec, and the earlier fixed-point kernels in `baofeng-dm32-firmware` |
| Source reader (the [reading room](#the-reading-room)) | The sources its brief names, for the questions its brief names. An upstream Codec 2 file only after the owner agrees, one named file for one question the documents and the black-box runs could not settle | Nothing | A fact sheet: each fact a number or one sentence in its own words, with the file name and the commit. The facts go in the reading log | Writing or reviewing c2fx code, tests or specification text, in this session or any later one. Handing back code, pseudocode or excerpts |
| Table importer | Upstream codebook data files only: lists of numbers | `tools/import_tables.py`, written in this repository | `src/tables/` and the provenance that goes with it | Opening `.c` or `.h` files |
| Implementer | This repository's specification, tables, vectors, and float model; RadioFoundry's MIT sources; public DSP literature | Vector and test scripts, which may call the upstream tools as black boxes | All of the library code | Everything in the spec writer's "does not" column, and upstream source of any kind |

The specification for a half of the codec is reviewed and merged before implementation of that half starts. The reading log names the specification revision each implementation phase was built from. When a black-box run settles a fact, the specification says how ("found by encoding pure tones and observing bits 0-6" or whatever the run was), so a reviewer can repeat it.

## Never open

This binds everyone who writes c2fx code, tests or specification text, in any role, for the whole session. If you write
for c2fx, do not open, search, or read:

- Upstream Codec 2 source (`.c`, `.h` and build files), wherever it is checked out or built
- The `dm32-m17` firmware (GPL-3.0) and its codec
- The earlier fixed-point Codec 2 kernels in the owner's `baofeng-dm32-firmware` repository (LGPL-derived)
- OpenRTX
- Any Codec 2 implementation, on the web or on disk

RadioFoundry (https://github.com/RadioFoundry/RadioFoundry) is MIT and may be read.

### The reading room

Those sources are closed to c2fx's writers, not to the project. A **source reader** may open them when all of this holds:

- It is a separate session with its own brief, which names the sources and the questions. An upstream Codec 2 file
  still needs the owner's agreement, one file for one question.
- It never touches this repository's code, tests or specification text: it does not write them or review them, before
  or after the read.
- It hands back **facts only**: a number, or one sentence in its own words, each with the file and the commit it came
  from. Never code, pseudocode or excerpts.

The facts go on a fact sheet, in the reading log below. Writers read the fact
sheet. They do not read the source, and they do not read the reader's working notes.

## Upstream tools

The pin is commit `310777b1c6f1af0bc7c72f5b32f80f6fd9136962` of <https://github.com/drowe67/codec2>.

The maintainer builds upstream at that commit outside every repository and gives agents a **black-box kit** holding only the built `c2enc`, `c2dec`, `c2sim`, the shared library they need, upstream's codebook data files (lists of numbers), `codec2.pdf`, the upstream README and license, and a file recording the commit and build. Agents run the tools and read only those files. The spec writer and the table importer may read the codebook data files as numbers; implementers need not. Scripts locate the kit through the `C2FX_BLACKBOX` environment variable.

## Reading log

| Date | Agent | Role | What was read or run | Why | Owner OK (for source reads) | Spec revision |
|---|---|---|---|---|---|---|
| 2026-11-24 | spec writer | Spec writer | S1: `doc/codec2.pdf` in the black-box kit (upstream commit `310777b1`, document revision `ff00a6e`, February 2025), read as a document, text extracted with `pdftotext`; nothing copied | Frame allocation, mode table, post-filter and phase-model structure, synthesis | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-24 | spec writer | Spec writer | S2: Kit `codebook/*.txt`: read as lists of numbers: `dlsp1`..`dlsp10` in full; headers and first values of `lsp1`, `lsp10`, `lsp8910`, `gecb`, `lspjmv1` | Which files hold the 3200 tables and their values | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-24 | spec writer | Spec writer | S3: `doc/README.md`, `doc/COPYING` in the kit; upstream's file listing from the PDF's table 3 | License and which file each open question would need (open questions) | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-24 | spec writer | Spec writer | S4: `UPSTREAM`, `SHA256SUMS` in the kit | Pinned commit and build of the black boxes | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-24 | spec writer | Spec writer | E1: `tools/blackbox/x01_header_and_layout.py`: `c2enc` header per mode; `c2dec` on headered/headerless input; flip each of 64 bits of a frame and decode | Header and which bits do what | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-24 | spec writer | Spec writer | E2: `x02_pitch_field.py`: decode 20 chosen w0 indices, fit harmonic frequencies; encode synthetic voiced input at known f0 | w0 field position, Gray code, law, exactness | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-24 | spec writer | Spec writer | E3: `x03_energy_field.py`: sweep the 32 energy values; band-sum offset across w0 | Energy step; level law; 512-bin band sum | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-24 | spec writer | Spec writer | E4: `x04_lsp_fields.py`: sweep each of ten 5-bit groups; regress random frames on the LSP to LPC model | LSP group order, tables, deltas, post-filter terms | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-24 | spec writer | Spec writer | E5: `x05_post_filter.py`: `--nopf` equality; 180-variant grid; part C: envelope DFT size scan | Post filter always on; constants not pinned | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-24 | spec writer | Spec writer | E6: `x06_first_harmonic.py`: steady frames at indices 33-40 | First harmonic scaled down below about 150 Hz | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-24 | spec writer | Spec writer | E7: `x07_interpolation.py`: steady A then B, follow a harmonic's amplitude | Energy and LSP interpolation weights; sub-frame timing | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-24 | spec writer | Spec writer | E8: `x08_voicing_and_state.py`: voicing patterns, determinism, start-up, extreme LSPs, all 128 pitches | Voicing observations (OQ-1), start-up (OQ-7), extremes (OQ-8) | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-24 | spec writer | Spec writer | E9: `c2sim <raw> --modelout`, `--rate 3200` (by hand, not scripted) | Model dump record size and w0 grid | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-24 | spec writer | Spec writer | L1: No literature was opened. Sections 5 and 7 rest on the PDF and on experiment; the minimum-phase construction is standard textbook material, not consulted | Recorded so the log is honest: nothing outside the kit's `doc/` and `codebook/` was read | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-24 | P2b table importer (Composer) | Table importer | Upstream codebook `dlsp1.txt` … `dlsp10.txt` (lists of integers) at commit `310777b1c6f1af0bc7c72f5b32f80f6fd9136962`, via the black-box kit; SHA-256 checked in `tools/import_tables.py` | Import the 3200 LSP quantizer tables into `src/tables/` as interoperability data | n/a (no source read) | c2-3200.md rev 2 |
| 2026-11-25 | source reader (Claude) | Source reader | `defines.h`, upstream commit `310777b1c6f1af0bc7c72f5b32f80f6fd9136962` | OQ-6 (FFT sizes, frame constants, synthesis window); answers entered in the spec as numbers or sentences only | yes, 2026-11-25 | c2-3200.md rev 3 uses the answers |
| 2026-11-25 | source reader (Claude) | Source reader | `quantise.c`, upstream commit `310777b1c6f1af0bc7c72f5b32f80f6fd9136962` | OQ-3 (post filter chain), OQ-4 (energy and level), OQ-8 (LSP handling, band edges); answers entered in the spec as numbers or sentences only | yes, 2026-11-25 | c2-3200.md rev 3 uses the answers |
| 2026-11-25 | source reader (Claude) | Source reader | `codec2.c`, upstream commit `310777b1c6f1af0bc7c72f5b32f80f6fd9136962` | OQ-1 (voicing bits), OQ-2 (first-harmonic factor, pitch interpolation), OQ-7 (start-up state); answers entered in the spec as numbers or sentences only | yes, 2026-11-25 | c2-3200.md rev 3 uses the answers |
| 2026-11-25 | spec writer | Spec writer | E10: `x09_post_filter_fit.py`: fit of `gamma`, `beta` and the energy constant against decoded harmonic levels | Post-filter exponents; energy offset | n/a (no source read) | c2-3200.md rev 3 |
| 2026-11-25 | spec writer | Spec writer | E11: `x10_w0_interpolation.py`: pitch of sub-frame a after voiced and unvoiced frames; start-up | `w0` interpolation; initial state | n/a (no source read) | c2-3200.md rev 3 |
| 2026-11-25 | spec writer | Spec writer | E12: `x07_interpolation.py` part C: 10-sample ramp resolution | Synthesis window shape | n/a (no source read) | c2-3200.md rev 3 |
| 2026-11-25 | P3a implementer | Implementer | This repository's `docs/spec/c2-3200.md` revision 3 (sections 1–6 and 9), `src/tables/`, and `vectors/`. No upstream source | Float-model front half: frame, dequantizers, interpolation, LSP to LPC, harmonic envelope | n/a (no source read) | c2-3200.md rev 3 |
| 2026-11-24 | P3b implementer | Implementer | This repository's `docs/spec/c2-3200.md` revision 4 (sections 4–9 and the defaults), `model/`, and `vectors/`. No upstream source | Float-model back half: post filter and level, phase, synthesis, lost frames | n/a (no source read) | c2-3200.md rev 4 |
| 2026-11-25 | P4a implementer | Implementer | This repository's `docs/spec/c2-3200.md` revision 5 (sections 2–6 and the defaults), `model/`, `src/tables/`, `vectors/`, and RadioFoundry `core/dsp/fxp.h` and `core/mbe/mbe_dsp.*`. No upstream Codec 2 source | Fixed-point decoder front half: frame unpack, dequantizers, LSP to LPC, harmonic envelope | n/a (no upstream source read) | c2-3200.md rev 5 |
| 2026-11-24 | spec writer | Spec writer | S5: same `doc/codec2.pdf` as S1, re-read for the encoder (sections 2.4, 2.5, 3.1-3.5, 3.7), nothing copied | Pitch, voicing, LPC, LSP, energy, window, decimation | n/a (no source read) | c2-3200.md rev 4 |
| 2026-11-24 | spec writer | Spec writer | E13: `x11_w0_quant.py` | w0 index from the analysis pitch; which 10 ms row | n/a (no source read) | c2-3200.md rev 4 |
| 2026-11-24 | spec writer | Spec writer | E14: `x12_energy_quant.py` | Energy index; low clip; which 10 ms row | n/a (no source read) | c2-3200.md rev 4 |
| 2026-11-24 | spec writer | Spec writer | E15: `x13_lsp_quant.py` | LSP search rule; targets below 25 Hz | n/a (no source read) | c2-3200.md rev 4 |
| 2026-11-24 | spec writer | Spec writer | E16: `x14_corpus_fields.py` | All four rules and both voicing bits, 2260 frames | n/a (no source read) | c2-3200.md rev 4 |
| 2026-11-24 | spec writer | Spec writer | E17: `x15_analysis_window.py` | Window center, Hann, 1/512 scale, LPC gain; sine disagrees | n/a (no source read) | c2-3200.md rev 4 |
| 2026-11-24 | spec writer | Spec writer | E18: `x16_pitch_behavior.py` | Tracking, octave behavior on pure tones | n/a (no source read) | c2-3200.md rev 4 |
| 2026-11-24 | spec writer | Spec writer | E19: `x17_voicing_bits.py` | Voicing bits are the two flags; tone-plus-noise table | n/a (no source read) | c2-3200.md rev 4 |
| 2026-11-24 | spec writer | Spec writer | L2: No further literature was opened. The thesis, the MBE paper and the LSP papers cited by the PDF were not read | Section 10.2 rests on the PDF and on E13-E19 | n/a (no source read) | c2-3200.md rev 4 |
| 2026-11-25 | spec writer | Spec writer | E20: `x18_energy_crosslink.py`: the energies of the committed vectors against the -10 dB scale; encoder scale against the decoder level offset | `E_MIN_DB`, `E_MAX_DB` and synthesis gain | n/a (no source read) | c2-3200.md rev 4 |
| 2026-11-25 | spec writer | Spec writer | E21: `x19_lsp_spacing.py`: tight-LSP frames through `c2dec` and the float model; a floor on `\|A\|^2`; overload sweep | Level gap on sharp-peaked frames; overload | n/a (no source read) | c2-3200.md rev 5 |
| 2026-11-25 | P5 implementer | Implementer | This repository's `docs/spec/c2-3200.md` revision 4 (sections 2, 3, 5, 10 and the defaults), `src/tables/`, `model/`, and `vectors/`. No upstream source | Float-model encoder: analysis window, LPC and LSPs, pitch tracking, the 6 dB voicing test with its post-rules (tilt reject, tilt accept, hysteresis bridging), the LPC white-noise floor, quantizers, CLI. Public literature cited in the headers: Hermes 1988 (subharmonic summation), Griffin and Lim 1988 (multiband excitation), Atal and Rabiner 1976 (voiced/unvoiced), Kabal and Ramachandran 1986 (LSP roots), Rabiner and Schafer (autocorrelation LPC) | n/a (no source read) | c2-3200.md rev 4 |
| 2026-11-25 | P4b implementer | Implementer | This repository's `docs/spec/c2-3200.md` revision 5 (sections 4 and 7–9 and the defaults), `model/`, and `vectors/`. No upstream source | Fixed-point decoder back half: minimum phase, harmonic synthesis, overlap-add, lost frames, public decode API | n/a (no source read) | c2-3200.md rev 5 |
| 2026-11-25 | P6a implementer | Implementer | This repository's spec (sections 3.3, 3.4, 10 and the defaults), float model, tables and test PCM | Fixed-point Hann window, LPC and LSP analysis, energy and LSP quantizers | n/a | `docs/spec/c2-3200.md` at `581e577` |
| 2026-11-26 | P6b voicing implementer | Implementer | This repository's spec (section 10.2.4 and the defaults), float voicing and encoder model, fixed-point pitch and analysis, and test PCM | Fixed-point SNR, tilt, and one-row voicing lookahead | n/a | `docs/spec/c2-3200.md` at `9390bc0` |
| 2026-11-26 | P6b encoder implementer | Implementer | This repository's spec (sections 2, 3 and 10 and the defaults), float encoder model, fixed-point analysis, pitch and voicing, and test PCM | Public streaming fixed-point encoder, frame packing, host tool, and model agreement test | n/a | `docs/spec/c2-3200.md` at `8e93650` |
| 2026-11-27 | P7 step 0 implementer | Implementer | This repository's source, report-level profile of the decoder, and public Arm architecture documentation for `smull`. No upstream source | Four bit-identical decoder speed-ups (envelope reuse, fused DFT, 64-bit `mulshr16`, table-direct `cfft`) | n/a | `docs/spec/c2-3200.md` unchanged |
| 2026-11-30 | spec writer (Claude) | Spec writer | I1: RadioFoundry (MIT) notes on c2fx 0.2.1: report 134 (an integrator's black-box comparison of `c2dec` with c2fx on air recordings and the committed vectors; it states that no Codec 2 source was read) and its prototype patch | Integrator evidence that the background-level rule is missing and audible; starting values for the constants, all replaced by E22 | n/a (no source read) | c2-3200.md rev 6 |
| 2026-11-30 | spec writer (Claude) | Spec writer | E22: `tools/blackbox/x20_background_level.py`: `c2dec` on runs of unvoiced frames followed by identical voiced frames (energy, pitch, envelope and voicing-bit pattern varied), on a fresh decoder, and on each committed vector up to a frame followed by 40 repeats of it; coherence of each harmonic. Through `c2bb.py`, which also reads the kit's ten `dlsp` tables as numbers. Nothing in the kit's `doc/`, `codebook/` or `lib/` was opened by hand, `codec2.pdf` was not re-read, and the kit's top-level directory names were listed once | The background-level rule: level, update, threshold, step, margin, initial value; which sub-frames are unvoiced and the 80 harmonics of an unvoiced sub-frame a (OQ-5, OQ-1) | n/a (no source read) | c2-3200.md rev 6 |
| 2026-11-30 | background-rule implementer (Claude) | Implementer | This repository's `docs/spec/c2-3200.md` revision 6 (sections 4, 7.1, 9 and the defaults), `model/`, `src/` and `vectors/`; RadioFoundry's MIT prototype patch for the rule (credited in `NOTICE`). `c2dec` as a black box through `tools/blackbox/x21_background_decoders.py`. No upstream source. The same session wrote revision 6 from black-box runs only, having read nothing an implementer may not | The background-level rule in the float model and the fixed-point decoder | n/a (no source read) | c2-3200.md rev 6 |
| 2026-12-01 | spec writer (Claude) | Spec writer | I2: c2fx's own whole-library review before the API freeze (issue #29): its measurements of the committed `vectors/*_c2dec.pcm` files against the decoders in this repository. It states that it read no Codec 2 source | That revision 6 is wrong about the first half of a (1,0) frame after a voiced frame, and a candidate rule resting on ten frames; confirmed and widened by E23 | n/a (no source read) | c2-3200.md rev 7 |
| 2026-12-01 | spec writer (Claude) | Spec writer | E23: `tools/blackbox/x22_subframe_a.py`: `c2dec` on one frame with its two voicing bits set each of the four ways after shared earlier frames, the first 80 samples compared for equality (made-up frames after voiced and unvoiced runs; the frame's pitch index varied; every frame of each committed vector); pairs of frames followed by x20's probes. Part H of `x20_background_level.py` rerun with the corrected rule. Through `c2bb.py`, which also reads the kit's ten `dlsp` tables as numbers. Nothing in the kit's `doc/`, `codebook/` or `lib/` was opened by hand, the kit was not listed, and `codec2.pdf` was not read | Which first half-frames are voiced, the pitch of sub-frame a, which sub-frames move the background estimate (spec 3.1, 4 and 7.1; OQ-1 and OQ-2 closed). Sections 9 and 11 of revision 7 are c2fx's own design, written from this repository's code | n/a (no source read) | c2-3200.md rev 7 |
| 2026-12-01 | pre-freeze implementer (Claude) | Implementer | This repository's `docs/spec/c2-3200.md` revision 7 (sections 3.1, 4, 7.1, 9, 11 and the defaults), `model/`, `src/`, `tests/` and `vectors/`; RadioFoundry's MIT sources, to see how it calls the library. `c2dec` as a black box through `tools/blackbox/x21_background_decoders.py`. No upstream source. The same session wrote revision 7 from black-box runs only, having read nothing an implementer may not | Sub-frame a's voicing and pitch, the 80-harmonic unvoiced sub-frame a and one random draw per harmonic, in the float model and the fixed-point decoder | n/a (no source read) | c2-3200.md rev 7 |
| 2026-12-26 | 1.1.0 lighter-decoder implementer (Claude) | Implementer | This repository's `src/`, `include/`, `tests/`, `vectors/`, build and tool files and documents (the specification only searched for its DFT passages); a compact form of the paired DFT and the proof-of-concept `trial.patch`, both handed over by a coordinator and written from c2fx and RadioFoundry code only; RadioFoundry's (MIT) instruction simulator scripts, their logs and its report on the DM-32UV's decoder load. No upstream source | The envelope DFT working bins b and 256 - b together; the post filter's beta product without a 64-bit multiply | n/a (no source read) | `docs/spec/c2-3200.md` unchanged |

## Open questions

The spec lists OQ-1 to OQ-13 (`docs/spec/c2-3200.md`, "Open questions"): facts the documents and black-box runs did not settle. OQ-6, OQ-3, OQ-4, OQ-8 and parts of OQ-1, OQ-2, OQ-7 were answered by the three source reads logged above. OQ-5 (the background-level rule) was closed in revision 6 by a black-box experiment, with no source read, and the same experiment settled most of what was left of OQ-1. Revision 7 closed OQ-1 and OQ-2 (which first half-frames are voiced, and their pitch) by a second one, `x22_subframe_a.py`. The rest await the owner's decision on further reads. OQ-10 to OQ-12 are the encoder half (pure-sine LPC energy, the pitch-search threshold, the voicing post-rules); they await the owner's decision on source reads.
