#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The c2fx Authors
"""x21: how c2fx's two decoders follow c2dec's background-level rule (spec 7.1).

Not a spec experiment: it measures this repository's decoders against c2dec. Build them first with
`make build/c2m_dec build/c2fx_dec`, or point C2FX_DECODERS at another build directory to measure an older tree.

A. The choice per harmonic. For every sixth frame with both voicing bits set, each decoder decodes the file up to
   that frame and then 40 repeats of it; each harmonic is read as steady or random (x20's coherence measure). The
   share of harmonics on which the decoder makes c2dec's choice.
B. Peak over rms of each 10 ms block (noise is about 2.5, a pulse train higher), by what the frame carries, on the
   committed speech vectors: the measure of RadioFoundry report 134. Median over the blocks of each class.
   background: both voicing bits set and energy index 13 or less. speech: both set and index 20 or more.
C. The same measure on a made-up worst case: 40 unvoiced frames, then 100 voiced frames at the same low level with a
   pitch that jumps every frame.
"""
import glob
import os
import subprocess
import numpy as np
import c2bb as b
import x20_background_level as x20

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
DECODERS = os.environ.get("C2FX_DECODERS", os.path.join(ROOT, "build"))
SPEECH = ("ten_second_countdown", "high_voice", "low_voice", "test_transmission")


def run(tool, frames):
    if not os.path.exists(os.path.join(DECODERS, tool)):
        subprocess.run(["make", "-C", ROOT, "build/c2m_dec", "build/c2fx_dec"], check=True, capture_output=True)
    i, o = b.tmp(".bin"), b.tmp(".raw")
    open(i, "wb").write(b"".join(frames))
    subprocess.run([os.path.join(DECODERS, tool), i, o], check=True, capture_output=True)
    a = np.fromfile(o, "<i2")
    os.remove(i)
    os.remove(o)
    return a


DECODE = (("c2dec", b.decode), ("float model", lambda f: run("c2m_dec", f)), ("fixed point", lambda f: run("c2fx_dec", f)))


def read_frames(path):
    blob = open(path, "rb").read()
    return [blob[k:k + 8] for k in range(0, len(blob) - 7, 8)]


def part_a():
    print("A. choice per harmonic against c2dec (decoders in %s)" % os.path.relpath(DECODERS, ROOT))
    print("   %-22s %7s %10s %13s %12s %12s" % ("file", "frames", "harmonics", "c2dec random", "float model", "fixed point"))
    tot = np.zeros(5)
    for path in sorted(glob.glob(os.path.join(ROOT, "vectors", "*.c2"))):
        raw = read_frames(path)
        cnt = np.zeros(5)
        for k in range(0, len(raw), 6):
            f = b.unpack(raw[k])
            if not (f["v0"] and f["v1"]):
                continue
            seq = raw[:k + 1] + [raw[k]] * 40
            pcm = [d(seq) for _, d in DECODE]
            if np.abs(pcm[0][k * 160:]).max() > 20000:
                continue
            f0 = b.w0_hz(f["w"])
            cnt[0] += 1
            for m in range(1, int(4000 // f0) + 1):
                c = [x20.coherence(p[(k + 7) * 160:(k + 41) * 160], m * f0)[0] for p in pcm]
                if x20.RANDOM <= c[0] <= x20.COHERENT:
                    continue
                cnt[1] += 1
                cnt[2] += c[0] < x20.RANDOM
                # A decoder agrees when its harmonic is on the same side; in between counts as a miss.
                for j in (1, 2):
                    side = c[j] < x20.RANDOM if c[0] < x20.RANDOM else c[j] > x20.COHERENT
                    cnt[2 + j] += side
        tot += cnt
        if cnt[1]:
            print("   %-22s %7d %10d %12.1f%% %11.1f%% %11.1f%%" % (os.path.basename(path)[:-3], cnt[0], cnt[1],
                  100 * cnt[2] / cnt[1], 100 * cnt[3] / cnt[1], 100 * cnt[4] / cnt[1]))
    print("   %-22s %7d %10d %12.1f%% %11.1f%% %11.1f%%" % ("all", tot[0], tot[1], 100 * tot[2] / tot[1],
          100 * tot[3] / tot[1], 100 * tot[4] / tot[1]))


def crest(pcm):
    x = np.asarray(pcm, float)
    r = np.sqrt((x * x).mean())
    return np.abs(x).max() / r if r > 0 else np.nan


def part_b():
    print("\nB. peak over rms of 10 ms blocks, median per class, speech vectors (c2dec from vectors/*_c2dec.pcm)")
    print("   %-22s %-12s %7s %8s %12s %12s" % ("file", "class", "blocks", "c2dec", "float model", "fixed point"))
    for name in SPEECH:
        raw = read_frames(os.path.join(ROOT, "vectors", name + ".c2"))
        ref = np.fromfile(os.path.join(ROOT, "vectors", name + "_c2dec.pcm"), "<i2")
        outs = [ref, run("c2m_dec", raw), run("c2fx_dec", raw)]
        cls = {"background": [], "speech": [], "unvoiced": []}
        for k, fr in enumerate(raw):
            f = b.unpack(fr)
            if f["v0"] and f["v1"] and f["e"] <= 13:
                key = "background"
            elif f["v0"] and f["v1"] and f["e"] >= 20:
                key = "speech"
            elif not f["v0"] and not f["v1"]:
                key = "unvoiced"
            else:
                continue
            cls[key] += [2 * k, 2 * k + 1]
        for key, blocks in cls.items():
            if not blocks:
                continue
            med = [np.nanmedian([crest(o[j * 80:(j + 1) * 80]) for j in blocks]) for o in outs]
            print("   %-22s %-12s %7d %8.2f %12.2f %12.2f" % (name, key, len(blocks), med[0], med[1], med[2]))


def part_c():
    print("\nC. 40 unvoiced frames, then 100 voiced frames at energy index 8 with a jumping pitch (flat envelope)")
    lcg = 1
    frames = [b.make_frame(0, 0, 40, 8, x20.FLAT)] * 40
    for _ in range(100):
        lcg = (lcg * 1664525 + 1013904223) & 0xFFFFFFFF
        frames.append(b.make_frame(1, 1, 10 + (lcg >> 16) % 101, 8, x20.FLAT))
    for name, dec in DECODE:
        pcm = dec(frames)[40 * 160:]
        med = np.nanmedian([crest(pcm[j * 80:(j + 1) * 80]) for j in range(len(pcm) // 80)])
        print("   %-12s median peak over rms %.2f" % (name, med))


if __name__ == "__main__":
    part_a()
    part_b()
    part_c()
