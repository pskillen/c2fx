#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The c2fx Authors
"""Check the WAV files `make wav` and `make wavfx` write, one per committed bitstream.

usage: check_wav.py <vectors dir> <model wav dir> <fixed wav dir>

Each file must be 8 kHz, mono, 16-bit, and hold 160 samples per 8-byte frame of its bitstream. The float model's
level must be within LEVEL_DB of the fixed-point decoder's: the two are separate programs (build/c2m_dec and
build/c2fx_dec) fed the same bits, so a broken header skip, sample format or converter shows in one of them.
Standard library only.
"""
import glob
import math
import os
import struct
import sys
import wave

LEVEL_DB = 0.5
QUIET_RMS = 2.0     # below this both decoders are compared by absolute difference, not by ratio


def read(path, frames):
    with wave.open(path, "rb") as w:
        fmt = (w.getnchannels(), w.getsampwidth(), w.getframerate())
        if fmt != (1, 2, 8000):
            raise ValueError("%s: channels, bytes per sample, rate are %s, expected (1, 2, 8000)" % (path, fmt))
        if w.getnframes() != 160 * frames:
            raise ValueError("%s: %d samples, expected %d" % (path, w.getnframes(), 160 * frames))
        raw = w.readframes(w.getnframes())
    pcm = struct.unpack("<%dh" % (len(raw) // 2), raw)
    return math.sqrt(sum(x * x for x in pcm) / max(len(pcm), 1))


def main(argv):
    if len(argv) != 4:
        print(__doc__.strip().splitlines()[2], file=sys.stderr)
        return 2
    vectors, model_dir, fixed_dir = argv[1:]
    sets = sorted(glob.glob(os.path.join(vectors, "*.c2")))
    if not sets:
        print("check_wav: no bitstreams in %s" % vectors, file=sys.stderr)
        return 1
    failed = 0
    for path in sets:
        name = os.path.basename(path)[:-3]
        frames = os.path.getsize(path) // 8
        try:
            model = read(os.path.join(model_dir, name + ".wav"), frames)
            fixed = read(os.path.join(fixed_dir, name + ".wav"), frames)
        except (OSError, ValueError, wave.Error) as err:
            print("check_wav: %s" % err, file=sys.stderr)
            failed = 1
            continue
        if max(model, fixed) < QUIET_RMS:
            ok, gap = abs(model - fixed) < QUIET_RMS, 0.0
        else:
            gap = 20 * math.log10(max(model, 1e-9) / max(fixed, 1e-9))
            ok = abs(gap) <= LEVEL_DB
        print("%-24s %4d frames  model rms %8.1f  fixed rms %8.1f  %+5.2f dB%s"
              % (name, frames, model, fixed, gap, "" if ok else "  FAIL"))
        failed |= not ok
    if failed:
        return 1
    print("check_wav: %d files, format and length right, levels within %.1f dB" % (len(sets), LEVEL_DB))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
