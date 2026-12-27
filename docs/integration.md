<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The c2fx Authors -->

# Integration guide

For firmware authors putting c2fx into a radio. The API is in [include/c2fx.h](../include/c2fx.h) and the build
targets are in the [README](../README.md). This page is what the header cannot say: where the library has been run,
what it cost there, and the mistakes integrators have already made.

The times were measured by RadioFoundry on the radios, on **c2fx 0.3.0**, whose code 1.0.x keeps. **1.1.0's decoder is
faster and has not been timed on a radio**; its instruction counts and sizes are given below. The older C-SKY
instruction counts are from 0.2.1 in a simulator, and say so where they appear.

## The short list

1. Call `c2fx_encode` and `c2fx_decode` from **one task**.
2. On C-SKY, build c2fx with `-mdsp -O2`, and put `-mdsp` on **c2fx's objects only**.
3. At the end of a transmission, feed the encoder **one zero-filled block** to get the last frame out.
4. Pass a null frame pointer for a lost frame. Deciding that a frame is bad is your job.
5. At the end of a reception, call **`c2fx_dec_flush`** and play what it returns: the last 10 ms.
6. Name your own code with a prefix of your own. `c2fx_` and `C2FX_` belong to the library.

## Calling rules

### One task

All state is in the objects you pass in, so the library has no locks and no globals. That makes two rules yours:

- **One state object, one caller at a time.** A `c2fx_enc_t` or a `c2fx_dec_t` belongs to one stream.
- **The scratch object is clobbered by every call.** The encoder and the decoder may share one `c2fx_scratch_t`, and so
  may several streams, as long as no call can interrupt another. Calls made from one task satisfy that. Two tasks, or a
  task and an interrupt handler, need a scratch object each.

On C-SKY there is a third reason for one task, the multiply unit: see [C-SKY](#c-sky-the-hilo-multiply-unit).

### Encoder: one frame of delay, and the flush

`c2fx_encode` takes 160 samples and returns 8 bytes, but the bytes describe the block **before** the one you just
passed: the voicing decision looks one block ahead.

- The **first call** after `c2fx_enc_init` returns an encoded silence frame. Send it or drop it; for a file, drop it.
- At the **end of a transmission**, the last block of speech is still inside the encoder. Call `c2fx_encode` once more
  with 160 zeros and send what it returns. What c2fx itself holds back is that one frame, 20 ms. An integrator who
  skipped this step lost the last 100 ms of every over, the rest of it in a queue of its own that was never drained:
  check yours.
- Call `c2fx_enc_init` at the start of each transmission.

### Decoder: lost frames

`c2fx_decode(d, NULL, pcm, scratch)` means "this frame was lost". The decoder repeats the last frame, quieter each
time, for four frames (80 ms), plays out its overlap tail, then gives silence and returns to its start-up state. The
next good frame fades in. The library never decides that a frame is bad: that belongs to the layer with the error
counts (in M17, the stream decoder).

### Decoder: the end of a reception

The decoder overlaps each half-frame with the next, so after the last frame of a transmission 10 ms of audio (80
samples, the falling half of the last half-frame) is still inside it. `c2fx_dec_flush(d, pcm)` writes those 80 samples
and then 80 zeros, one block of 160 in all, and leaves the decoder ready for the next transmission. Play the block, or
its first half. Without it the audio stops at full level: measured on the speech vectors, the unplayed tail has 0.60
to 0.75 of the level of the last half-frame played.

It takes no scratch object and decodes nothing, so it costs a copy of 80 samples.

Call `c2fx_dec_init` once, when the decoder object is created; an object that is all zeros (a static one) is already
initialized.

**Do not call `c2fx_dec_init` at the start of each reception.** It also throws away the background level the decoder
has learned from the channel, which the background-level rule needs before it can tell quiet voiced frames from
speech. From a cold start the estimate first comes within 6 dB of its end-of-file value after 0.28 s, 0.48 s and 1.20 s
on three of the speech vectors, and until then the rule is only partly in effect. The flush keeps the estimate, as the
return to start-up after five lost frames does, on the same reasoning: the background has not changed because a
transmission ended. Use `c2fx_dec_init` again only when the decoder moves to something unrelated, another channel or
another talk group, where the old level means nothing.

### Delay

| Where | Samples | Why |
|---|---|---|
| Encoder | 160 | `c2fx_encode` returns the frame of the block before the one it was just given |
| Decoder | 160 | A frame's parameters are centered on the last sample of the block that `c2fx_decode` returns for it |
| Blocks | 160 | A block is collected before the call and played after it |

So the decoded stream lags the encoder's input by 320 samples (40 ms) sample for sample, and mouth to ear it is 60 ms
plus the transport. Measured through the host tools: a gated pulse train comes out 165 samples late where 160 is
expected, the tools having dropped the encoder's first frame. The last 80 samples of a transmission are a further
case: they come out only with `c2fx_dec_flush`.

### Names

The library's API is the names `include/c2fx.h` declares. `include/c2fx_types.h` ships with it and has to be on the
include path, but everything in it is private (its names begin `C2FX_PRIV_` and `c2fx_priv_`, or are members of the
three objects) and changes without notice. The prefixes `c2fx_` and `C2FX_` are reserved for the library, including
for names it has not used yet: an integrator's `c2fx_port_...` could collide with a later release at link time.

## Memory

| Object | Bytes | Alignment | Lifetime |
|---|---|---|---|
| `c2fx_dec_t` | 412 | 4 | One per receive stream, kept between calls |
| `c2fx_enc_t` | 1,064 | 4 | One per transmit stream, kept between calls |
| `c2fx_scratch_t` | 5,392 | 8 on Arm, 4 on C-SKY | Any time; contents need not survive between calls |
| decoder-only `c2fx_scratch_t` (`-DC2FX_NO_ENCODER`) | 4,504 | 4 | The same |

Sizes are `sizeof` on Cortex-M4 and on CK803S, the same on both. `C2FX_DEC_BYTES`, `C2FX_ENC_BYTES` and
`C2FX_SCRATCH_BYTES` give them at compile time.

- **Declare the objects with their types** (`static c2fx_scratch_t scratch;`). If you carve them out of a byte pool,
  align the block to the figure above: the scratch object holds 64-bit integers.
- **Stack.** The large buffers are in the scratch object, not on the stack. By static analysis (GCC's own frame sizes
  summed along the deepest call chain), on Cortex-M4 at `-Os` and at `-O2` `c2fx_decode` needs about 450 bytes of
  stack and `c2fx_encode` about 425: allow 512 for each, plus what your interrupt frames need. **C-SKY needs more**,
  so that 512 is a Cortex-M4 allowance only. On CK803S (1.1.0, GCC 14.2):

  | CK803S build | `c2fx_decode` | `c2fx_encode` |
  |---|---|---|
  | `-Os` | 632 | 488 |
  | `-mdsp -O2` | 760 | 924 |

  On the DM-32UV the audio task's deepest path was not c2fx's, at `-Os` and at `-O2` alike (measured before 1.1.0).
- **No heap, no globals, no floating point**, and nothing from libm. CI checks every build for a floating-point or
  libm reference.
- **What it does need at link time:** `memcpy`, `memset` and `memmove`, which the compiler calls for struct copies and
  clears, and the compiler's own 64-bit integer helpers where the core lacks the instructions (`__aeabi_lmul` and
  friends on Arm; `__muldi3`, the shifts and the divisions on C-SKY without `-mdsp`). `tools/allowed_undefined.txt` is
  the whole list, and CI fails on any other undefined symbol. A bare-metal image without a C library must supply the
  three memory functions.

### What the compiler must do

The library is C99, and relies on four things C99 leaves to the implementation. GCC and Clang do all four on every
target, and `src/c2fx_decode.c` checks each at compile time, so another compiler either does the same or fails to
build:

- `int` is at least 32 bits;
- signed integers are two's complement;
- `>>` on a negative value is an arithmetic shift (it keeps the sign);
- converting an unsigned value that does not fit to a signed type wraps (so `(int32_t)0xFFFFFFFFu` is -1).

The sanitizers cannot see these: they are defined behavior, just not the same everywhere.

## Flash and what to leave out

| Build | Decoder | Encoder | Total |
|---|---|---|---|
| Cortex-M4, `-Os` | 7,716 | 7,705 | 15,437 |
| CK803S, `-Os` | 9,150 | 9,701 | 18,865 |
| CK803S, `-mdsp -O2` | 13,256 | 14,377 | 27,647 |
| Cortex-M4, `-O2` | | | 18,667 |

Bytes of code and constants in the whole archive, as `tools/size_report.sh` counts them, on the revision that added
this page (after 0.2.1, with the background-level rule). CI holds the first three builds to the budgets in
`tools/budgets.txt`. A linked image is smaller where the linker drops unused sections.

On the revision that settled the API for the freeze the decoder is a little smaller, with the flush included: 7,640 B
on Cortex-M4 `-Os`, 9,114 B on CK803S `-Os` and 13,156 B on CK803S `-mdsp -O2`. The CK803S `-Os` decoder has 102 B
left of its 9,216 B budget (it had 66 B on the table's revision), the tightest budget in the project.

In 1.1.0 the decoder is 7,820 B on Cortex-M4 `-Os` (GCC 13.3), 9,160 B on CK803S `-Os` (56 B left) and 13,284 B on
CK803S `-mdsp -O2`.

The cross builds use `-ffreestanding -fbuiltin`: a toolchain with no C library builds the archive, and the code is
byte for byte what it is without the two flags.

- **Decoder only:** build with `C2FX_NO_ENCODER=1` and compile your own code with `-DC2FX_NO_ENCODER`. The encoder's
  code, its window table and its part of the scratch object go.
- **Your own DSP kernels:** build with `EXTERNAL_DSP=1` (the library is then compiled with `-DC2FX_EXTERNAL_DSP`) and
  link the five functions declared in [src/dsp/c2fx_dsp.h](../src/dsp/c2fx_dsp.h): `c2fx_cos`, `c2fx_exp2_q11`,
  `c2fx_log2_q11`, `c2fx_rfft512` and `c2fx_irfft512`. That saves the library's own tables and FFT where the firmware
  already has them. The contract is exact, not approximate: the header gives each function's rounding, and they match
  RadioFoundry's `mbe_*` helpers. A kernel that rounds differently changes the decoded samples. Check yours with the
  bench CRCs below. These five names, their prototypes and their rounding are inside the 1.x promise.
  Leave out `src/dsp/c2fx_fft.c`, `c2fx_math.c` and `c2fx_tables.c` and nothing else: `src/dsp/c2fx_exp2_tab.c` is
  still needed, because the envelope reads that table itself.

### Which files to compile

If your build compiles c2fx's sources itself, take the lists from [c2fx.mk](../c2fx.mk) and do not copy them:

```make
include third_party/c2fx/c2fx.mk
C2FX_SRCS := $(C2FX_SRCS_DECODER) $(C2FX_SRCS_ENCODER) $(C2FX_SRCS_DSP)
SRCS += $(addprefix third_party/c2fx/,$(C2FX_SRCS))
```

| Variable | Files | When |
|---|---|---|
| `C2FX_SRCS_DECODER` | 11: the decoder and what both halves share | Always |
| `C2FX_SRCS_ENCODER` | 5 | Unless everything is compiled with `-DC2FX_NO_ENCODER` |
| `C2FX_SRCS_DSP` | 3: the library's own kernels | Unless c2fx is compiled with `-DC2FX_EXTERNAL_DSP` |
| `C2FX_INCLUDE_DIRS` | `include src src/tables src/dsp` | For c2fx's own files; your code needs `include` only |

The variable names are stable across 1.x. A minor release may add or move a file, and a build that includes `c2fx.mk`
follows without a change. `src/c2fx_version.c` needs no `-DC2FX_VERSION`: it takes the version from `c2fx.h`.

## Optimization level

| Target | Use | Why |
|---|---|---|
| Cortex-M4 and other Armv7-M / Armv8-M Mainline | `-O2` | The core has a 32x32 to 64 multiply (`smull`) and the library uses it. The measured figures below are at `-O2`. `-Os` is 3.2 KB smaller, and slower by an amount not measured on a radio |
| C-SKY CK803S | `-mdsp -O2` on c2fx's objects | Without `-mdsp` every 32x32 to 64 product is a call to `__muldi3`, about 46 % of all instructions executed. See the next section |

`-DC2FX_MULSHR16_SPLIT` forces the two-product form of the Q15 multiply on a core where the build would pick the
64-bit one. The output is identical either way. It is for a core in that list whose long multiply is slow; the radios
measured here do not need it.

## C-SKY: the HI/LO multiply unit

The CK803S has a multiply unit with two result registers, HI and LO. GCC uses it only when told (`-mdsp`), and then
turns every 32x32 to 64 product, signed, unsigned and accumulating, into one instruction and two register moves.

**Build c2fx with `-mdsp -O2`** (`make cross-csky CSKY_DSP=1`). Measured on 0.2.1, instructions per 20 ms frame, on the
DM-32UV image in an instruction-level simulator (speech frames; bench workloads in brackets):

| Build of c2fx | Encode | Decode | c2fx flash |
|---|---|---|---|
| `-Os` | 1.56 M (1.50 M) | 2.40 M (2.38 M) | 14.8 KB |
| `-mdsp` | 0.64 M (0.62 M) | 1.38 M (1.35 M) | 14.7 KB |
| `-mdsp -O2` | **0.54 M (0.52 M)** | **1.21 M (1.18 M)** | 23.3 KB |

All three builds decode and encode 196 check frames bit for bit the same as the host. `-mdsp` alone gets most of the
gain for no flash; `-O2` on top costs about 8.5 KB. The flash column is c2fx's code in that linked image at 0.2.1; the
table under [Flash](#flash-and-what-to-leave-out) is the whole archive on this revision.

**Decode, 1.0.1 against 1.1.0**, `-mdsp -O2`, GCC 14.2, c2fx alone with its own FFT, in the same simulator:

| Instructions per decode | 1.0.1 | 1.1.0 |
|---|---|---|
| RadioFoundry's bench frame, fresh state | 1,205,688 | 884,075 (-26.7 %) |
| 12 speech frames, mean | 1,229,047 | 907,946 (-26.1 %) |
| 12 speech frames, most | 1,260,352 | 938,870 |

**Put `-mdsp` on c2fx's objects only, and keep every c2fx call in one task.** HI and LO are extra processor state. A
typical RTOS port for this core saves neither on a context switch nor on interrupt entry (RadioFoundry's FreeRTOS port
on the DM-32UV does not). So:

- if two tasks both use HI/LO, a switch between them corrupts a product silently;
- if an interrupt handler uses HI/LO, it corrupts whatever it interrupted.

With `-mdsp` on c2fx alone and all c2fx calls in one task (the audio task), there is one user and the registers
never need saving. `-mdsp` as a platform-wide flag is **not** safe: it makes every file a user. If another component
in the same image already uses the unit (a vendor vocoder, for example), it must run in that same task too.

Two things that help:

- A link-time check that no HI/LO instruction lies outside the objects you allowed. RadioFoundry's
  `tools/csky_hilo_check.py` does this from the link map.
- The linker keeps the first object's ISA attribute, so `objdump -d` of the linked image prints HI/LO instructions as
  `.long`. Disassemble the objects, or patch the attribute in a copy.

## Measured figures (c2fx 0.3.0)

Measured by RadioFoundry's on-radio bench, which times the decoder on received frames and on its own test stream.

| Radio | Core | Build | Decode per 20 ms frame | Encode per frame |
|---|---|---|---|---|
| DM-1701 | Cortex-M4 at 144 MHz | `-O2` | **8.5 ms** average, **13.6 ms** peak | 4.2 ms average, 7.6 ms peak |
| DM-32UV | C-SKY CK803S at 168 MHz | `-mdsp -O2` | **14.7 ms** average, **18.7 ms** peak | 5.7 ms average, 6.0 ms peak |

One decode alone, with interrupts masked, takes 6.7 ms on the DM-1701 and 11.4 ms on the DM-32UV; the rest of the
average is the radio's other work landing in the middle of a decode.

Read them with care:

- **The peak is what the audio task must fit.** On the DM-32UV the worst frame took 18.7 ms of its 20, 94 % of real
  time, so it keeps up with little to spare; a received call of 438 frames lost and dropped none. Leave the
  DM-32UV's audio task nothing else to do while it decodes.
- **The DM-1701 needs 144 MHz.** On 0.2.1 at 72 MHz the average was 18.3 ms, 91 % of the frame, with peaks over real
  time. Decode at 144 MHz.
- On 0.2.1 the DM-1701 took 8.6 ms on average and 15.1 ms at peak, so 0.3.0's changes to the decoder cost nothing
  measurable there.

## Checking your port

**The decoder.** `vectors/expected_crc.txt` holds a CRC-32 of the decoded PCM (little-endian bytes) for each committed
bitstream, and `build/c2fx_crc <file.c2>...` prints them on a host. Decode one whole vector on the target and compare:
it proves the compiler, the flags and any DSP kernels of your own in one number.

**The encoder.** `vectors/expected_enc_crc.txt` holds a CRC-32 of the frames `c2fx_encode` gives for each PCM file
under `tests/data`, and `build/c2fx_crc --encode <file.pcm>...` prints them. The encoder has its own FFT and 64-bit
arithmetic that no decoder vector exercises, so check it separately. On the target: `c2fx_enc_init`; feed the file
160 samples at a time; leave out the first frame returned; after the last block feed 160 zeros; the CRC is over the
8 bytes of every frame kept, in order. N blocks give N frames. `tests/data/voice/test_transmission.pcm` is the
shortest speech file (104 frames, 33 KB).

The CRC is the common CRC-32, the one zlib computes. `host/c2fx_crc.c` is the two loops, short enough to copy. Both
files change whenever the samples or the bits do (the decoder's did in 0.3.0), so take them from the release you
build. A kernel of your own that is one count off in one place does change them: `make test-external-dsp` checks
that. 1.1.0 changed nine of the decoder's CRCs and none of the encoder's.

Not yet in this repository: a way to run the C-SKY build and compare its output with the host in CI
([issue #37](https://github.com/pskillen/c2fx/issues/37)). CI builds both C-SKY archives and checks their size and
their symbols. The bit-for-bit comparison in the C-SKY section was run on 0.2.1 in RadioFoundry's simulator; nothing
0.3.0 has since run on a DM-32UV, where RadioFoundry's bench stream gave the same decoder CRC and encoded frame as on a
DM-1701 and on x86. Run the CRC check above on the radio when you take a new release.
