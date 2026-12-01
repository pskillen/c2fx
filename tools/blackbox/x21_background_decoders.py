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
D. Sub-frame a on the speech vectors (spec 3.1, x22_subframe_a.py): how periodic the first half of a frame is, by the
   frame's voicing bits and the previous sub-frame b's voicing. Two numbers over the 100 samples centered on
   sub-frame a (samples 30..129 of the frame), for frames whose pitch is 160 Hz or more: the autocorrelation at the
   frame's pitch lag, and the power at the harmonics over the power midway between them, in dB.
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


def harmonic_contrast(seg, f0):
    """Power at the harmonics over power midway between them, dB (Hann window, 4096-point transform)."""
    s = np.abs(np.fft.rfft(np.asarray(seg, float) * np.hanning(len(seg)), 4096)) ** 2
    df = b.FS / 4096.0
    m = np.arange(1, int(3600 // f0) + 1)
    on = s[np.round(m * f0 / df).astype(int)].sum()
    off = s[np.round((m - 0.5) * f0 / df).astype(int)].sum()
    return 10 * np.log10((on + 1e-9) / (off + 1e-9))


def autocorr(seg, lag):
    x = np.asarray(seg, float)
    x = x - x.mean()
    k = int(round(lag))
    a, c = x[:-k], x[k:]
    den = np.sqrt((a * a).sum() * (c * c).sum())
    return float((a * c).sum() / den) if den > 0 else 0.0


def part_d():
    print("\nD. sub-frame a on the speech vectors: autocorrelation at the pitch lag / harmonic contrast in dB,")
    print("   mean over the frames of each class with a pitch of 160 Hz or more (c2dec from vectors/*_c2dec.pcm)")
    print("   %-26s %5s %14s %14s %14s" % ("frames", "n", "c2dec", "float model", "fixed point"))
    acc = {}
    for name in SPEECH:
        raw = read_frames(os.path.join(ROOT, "vectors", name + ".c2"))
        ref = np.fromfile(os.path.join(ROOT, "vectors", name + "_c2dec.pcm"), "<i2")
        outs = [ref, run("c2m_dec", raw), run("c2fx_dec", raw)]
        prev_b = 0
        for k, fr in enumerate(raw):
            f = b.unpack(fr)
            f0 = b.w0_hz(f["w"])
            key = ((f["v0"], f["v1"]), prev_b)
            prev_b = f["v1"]
            if key[0] == (1, 1) or f0 < 160 or (k + 1) * 160 > min(len(o) for o in outs):
                continue
            rows = acc.setdefault(key, [])
            rows.append([(autocorr(o[k * 160 + 30:k * 160 + 130], b.FS / f0),
                          harmonic_contrast(o[k * 160 + 30:k * 160 + 130], f0)) for o in outs])
    for key in sorted(acc, key=lambda kk: (kk[0], kk[1])):
        m = np.array(acc[key]).mean(axis=0)
        print("   (%d,%d) after %-16s %5d %14s %14s %14s"
              % (key[0][0], key[0][1], "voiced b" if key[1] else "unvoiced b", len(acc[key]),
                 "%5.2f / %4.1f" % tuple(m[0]), "%5.2f / %4.1f" % tuple(m[1]), "%5.2f / %4.1f" % tuple(m[2])))


if __name__ == "__main__":
    part_a()
    part_b()
    part_c()
    part_d()
