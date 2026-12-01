#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The c2fx Authors
"""x22: which first half-frames c2dec plays voiced (spec sections 3.1, 4 and 7.1).

A codec frame k covers output samples 160k .. 160k+159. Its first 80 samples are the falling half of the previous
frame's sub-frame b plus the rising half of its own sub-frame a, and nothing of its own sub-frame b. So two decodes
that share every frame before k, and whose frame k differs only in the two voicing bits, give the same first 80
samples exactly when c2dec builds the same sub-frame a for both. c2dec is deterministic, so "the same" is tested bit
for bit. That is the measure of parts A, B, C and F: no threshold, no fit.

The rule tested (R7): sub-frame a is voiced when bit 0 is set and either bit 1 is set or the previous frame's
sub-frame b was voiced (its bit 1). Revision 6 of the spec had (R6): voiced only when bits 0 and 1 are both set.
The two differ on one case: a (1,0) frame after a voiced sub-frame b.

A. Made-up frames, after a voiced run and after an unvoiced run, over pitches, levels and envelopes: which of the
   four bit patterns share their first 80 samples.
B. The same when the frame's pitch differs from the run's: the pitch of a voiced sub-frame a of a (1,0) frame.
C. An unvoiced sub-frame a does not depend on the frame's pitch index at all (with x20 part C: 80 harmonics 50 Hz
   apart).
D. Periodicity of sub-frame a's zone, as a number: autocorrelation at the pitch lag.
E. The background estimate: (1,0) frames that each follow a voiced sub-frame b move it only by their sub-frame b.
F. Every frame of every committed vector, with its two voicing bits set each of the four ways.

Parts E and F need x20_background_level.py beside this file; F needs vectors/*.c2. Runs in a few minutes.
"""
import glob
import itertools
import os
import numpy as np
import c2bb as b
import x20_background_level as x20

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
PATTERNS = ((0, 0), (0, 1), (1, 0), (1, 1))
ENVELOPES = (("flat", [10] * 10), ("uneven", [8, 12, 9, 11, 12, 10, 9, 10, 11, 10]),
             ("peaky", [3, 20, 3, 20, 10, 10, 10, 10, 3, 10]))


def r7(bits, prev_b):
    """Rule R7: is sub-frame a voiced?"""
    return bool(bits[0] and (bits[1] or prev_b))


def r6(bits, prev_b):
    """Revision 6's rule."""
    return bool(bits[0] and bits[1])


def with_bits(frame_, bits):
    v = b.bits(frame_)
    v = b.put(v, 0, 1, bits[0])
    v = b.put(v, 1, 1, bits[1])
    return b.frame(v)


def first_half(pre, test):
    """The first 80 samples of the frame test, decoded after the frames pre."""
    pcm = b.decode(list(pre) + [test])
    return pcm[len(pre) * 160:len(pre) * 160 + 80]


def groups(pre, test):
    """Partition of the four bit patterns of frame test by their first 80 samples. Returns a tuple of four labels."""
    seen = []
    out = []
    for bits in PATTERNS:
        h = first_half(pre, with_bits(test, bits)).tobytes()
        if h not in seen:
            seen.append(h)
        out.append(seen.index(h))
    return tuple(out)


def predicted(rule, prev_b, same_pitch=True):
    """The partition a rule predicts: patterns that give the same sub-frame a share a label.

    A voiced sub-frame a also has a pitch: the midpoint when both neighbors are voiced, else the voiced neighbor's
    (part B). When the frame's pitch index equals the previous frame's, the three are one pitch."""
    seen = []
    out = []
    for bits in PATTERNS:
        v = rule(bits, prev_b)
        key = (v, None)
        if v and not same_pitch:
            key = (v, "midpoint" if prev_b and bits[1] else "previous" if prev_b else "current")
        if key not in seen:
            seen.append(key)
        out.append(seen.index(key))
    return tuple(out)


def show(g):
    return " ".join("%d%d:%s" % (p[0], p[1], "ab"[x] if x < 2 else "c") for p, x in zip(PATTERNS, g))


def part_a():
    print("A. first 80 samples of a test frame under the four bit patterns; patterns with one letter are identical")
    print("   40 quiet unvoiced frames, then a run of 12 frames (voiced (1,1), or unvoiced (0,0)), then the test frame.")
    print("   Run and test frame share pitch index, energy index and envelope.")
    tally = {}
    for prev_b, name in ((1, "voiced"), (0, "unvoiced")):
        got = {}
        n = 0
        for wi, e, (_, lsp) in itertools.product((5, 20, 37, 50, 64, 80, 100, 120, 127), (6, 12, 18, 24), ENVELOPES):
            pre = [b.make_frame(0, 0, wi, 2, lsp)] * 40 + [b.make_frame(prev_b, prev_b, wi, e, lsp)] * 12
            g = groups(pre, b.make_frame(1, 1, wi, e, lsp))
            got[g] = got.get(g, 0) + 1
            n += 1
        tally[prev_b] = (got, n)
        print("   after a %s run, %d cases (9 pitch indices x 4 energy indices x 3 envelopes):" % (name, n))
        for g, c in sorted(got.items(), key=lambda kv: -kv[1]):
            print("     %4d  %s%s%s" % (c, show(g), "   = R7" if g == predicted(r7, prev_b) else "",
                                       "   = R6" if g == predicted(r6, prev_b) else ""))
    print("   as the very first frame of a decode (no frame before it), 9 pitch indices x 3 energy indices:")
    got = {}
    for wi, e in itertools.product((5, 20, 37, 50, 64, 80, 100, 120, 127), (6, 12, 18)):
        g = groups([], b.make_frame(1, 1, wi, e, ENVELOPES[0][1]))
        got[g] = got.get(g, 0) + 1
    for g, c in sorted(got.items(), key=lambda kv: -kv[1]):
        print("     %4d  %s%s" % (c, show(g), "   = R7 with the previous sub-frame b unvoiced" if g == predicted(r7, 0) else ""))
    return tally


def part_b():
    print("\nB. the pitch of a voiced sub-frame a in a (1,0) frame: a voiced run at pitch index wa, then a test frame at")
    print("   another pitch index wb, energy index and envelope")
    cases = [c for c in itertools.product((20, 50, 80, 110), (30, 64, 100, 127), (8, 20), (10, 22)) if c[0] != c[1]]
    got = {}
    free = 0
    prev = 0
    mid = 0
    for wa, wb, ea, eb in cases:
        pre = [b.make_frame(0, 0, wa, 2, ENVELOPES[0][1])] * 40 + [b.make_frame(1, 1, wa, ea, ENVELOPES[1][1])] * 12
        lsp = ENVELOPES[2][1]
        g = groups(pre, b.make_frame(1, 1, wb, eb, lsp))
        got[g] = got.get(g, 0) + 1
        h10 = first_half(pre, b.make_frame(1, 0, wb, eb, lsp)).tobytes()
        others = {first_half(pre, b.make_frame(1, 0, w, eb, lsp)).tobytes() for w in (0, 37, 64, 90, 127)}
        free += others == {h10}
        prev += h10 == first_half(pre, b.make_frame(1, 1, wa, eb, lsp)).tobytes()
        mid += h10 == first_half(pre, b.make_frame(1, 1, wb, eb, lsp)).tobytes()
    n = len(cases)
    for g, c in sorted(got.items(), key=lambda kv: -kv[1]):
        print("     %4d of %d  %s%s" % (c, n, show(g), "   = R7 with the pitches below" if g == predicted(r7, 1, False) else ""))
    print("   the (1,0) first half is the same for the frame's pitch index set to 0, 37, 64, 90, 127: %d of %d" % (free, n))
    print("   it equals the first half of a (1,1) frame carrying the PREVIOUS frame's pitch index wa:  %d of %d" % (prev, n))
    print("   it equals the first half of the (1,1) frame at wb (the midpoint pitch of x10):            %d of %d" % (mid, n))
    print("   So sub-frame a of a (1,0) frame after a voiced sub-frame b is voiced at the previous frame's pitch,")
    print("   with the interpolated energy and envelope, and its own frame's pitch index does not reach it.")


def part_c():
    print("\nC. an unvoiced sub-frame a against the frame's pitch index: first 80 samples of a (0,0) test frame whose")
    print("   pitch index is varied over 0, 5, 20, 37, 50, 64, 80, 100, 120, 127, everything else held")
    for prev_b, name in ((1, "voiced"), (0, "unvoiced")):
        same = 0
        n = 0
        for wi, e, (_, lsp) in itertools.product((20, 64, 110), (8, 16, 22), ENVELOPES):
            pre = [b.make_frame(0, 0, wi, 2, lsp)] * 40 + [b.make_frame(prev_b, prev_b, wi, e, lsp)] * 12
            halves = {first_half(pre, b.make_frame(0, 0, wt, e, lsp)).tobytes()
                      for wt in (0, 5, 20, 37, 50, 64, 80, 100, 120, 127)}
            same += len(halves) == 1
            n += 1
        print("   after a %s run: all ten pitch indices give the same 80 samples in %d of %d cases" % (name, same, n))
    pre = [b.make_frame(0, 0, 64, 2, ENVELOPES[0][1])] * 40 + [b.make_frame(1, 1, 64, 16, ENVELOPES[0][1])] * 12
    halves = {first_half(pre, b.make_frame(1, 1, wt, 16, ENVELOPES[0][1])).tobytes() for wt in (20, 50, 64, 80, 100)}
    print("   control, a voiced (1,1) test frame after a voiced run, five pitch indices: %d different first halves"
          % len(halves))


def periodicity(seg, lag):
    """Normalized autocorrelation of a segment at one lag (samples, may be fractional: linear interpolation)."""
    x = np.asarray(seg, float)
    x = x - x.mean()
    k = int(np.floor(lag))
    fr = lag - k
    n = len(x) - k - 1
    a = x[:n]
    sh = (1 - fr) * x[k:k + n] + fr * x[k + 1:k + 1 + n]
    den = np.sqrt((a * a).sum() * (sh * sh).sum())
    return float((a * sh).sum() / den) if den > 0 else 0.0


def part_d():
    print("\nD. autocorrelation at the pitch lag over the 120 samples centered on sub-frame a (samples 20..139 of the")
    print("   test frame), pitch index 64 to 127 (period 20 to 36 samples), energy indices 10, 16, 22, three envelopes;")
    print("   mean and range over the cases. A voiced run or an unvoiced run comes before the test frame.")
    print("   %-28s %5s %22s" % ("test frame", "cases", "mean (min .. max)"))
    for prev_b, pname in ((1, "after voiced b"), (0, "after unvoiced b")):
        for bits in PATTERNS:
            vals = []
            for wi, e, (_, lsp) in itertools.product((64, 80, 100, 127), (10, 16, 22), ENVELOPES):
                pre = [b.make_frame(0, 0, wi, 2, lsp)] * 40 + [b.make_frame(prev_b, prev_b, wi, e, lsp)] * 12
                pcm = b.decode(pre + [b.make_frame(bits[0], bits[1], wi, e, lsp)] * 2)
                seg = pcm[len(pre) * 160 + 20:len(pre) * 160 + 140]
                vals.append(periodicity(seg, b.FS / b.w0_hz(wi)))
            print("   (%d,%d) %-22s %5d %8.2f (%5.2f .. %5.2f)   R7: sub-frame a %s"
                  % (bits[0], bits[1], pname, len(vals), np.mean(vals), min(vals), max(vals),
                     "voiced" if r7(bits, prev_b) else "unvoiced"))


def part_e(probes, margin):
    print("\nE. the background estimate: 60 unvoiced frames at energy index 4, then ten pairs of frames at index e2,")
    print("   then the probes of x20 (the boundary is the estimate plus the margin, output dB).")
    print("   Predictions count an update of 0.1 per unvoiced sub-frame, an unvoiced sub-frame a at 80 harmonics.")
    print("   %-22s %4s %3s %14s %8s %8s" % ("pair", "w0", "e2", "boundary", "R7", "R6"))
    lev0, _ = x20.harmonic_levels(0, x20.FLAT)
    worst = {"R7": 0.0, "R6": 0.0}
    for wi in (50, 80, 110):
        levb, _ = x20.harmonic_levels(wi, x20.FLAT)
        la = lambda e: x20.mean_power(lev0, e)
        lb = lambda e: x20.mean_power(levb, e)
        for e2 in (10, 14):
            for pair in (((1, 1), (1, 0)), ((0, 0), (1, 0)), ((1, 1), (0, 1))):
                seq = x20.unvoiced(wi, 4, x20.FLAT, 60)
                for _ in range(10):
                    seq = seq + [b.make_frame(pair[0][0], pair[0][1], wi, e2, x20.FLAT),
                                 b.make_frame(pair[1][0], pair[1][1], wi, e2, x20.FLAT)]
                lo, hi = x20.boundary_all(probes, seq)
                pred = {}
                for name, rule in (("R7", r7), ("R6", r6)):
                    bg = (0.9 * la(4) + lb(4)) / 1.9
                    prev_b, prev_e = 0, 4
                    for k in range(20):
                        bits = pair[k % 2]
                        if not rule(bits, prev_b):
                            bg += x20.BETA * (la(0.5 * (prev_e + e2)) - bg)
                        if not bits[1]:
                            bg += x20.BETA * (lb(e2) - bg)
                        prev_b, prev_e = bits[1], e2
                    pred[name] = bg + margin
                mid = 0.5 * (lo + hi)
                differ = abs(pred["R7"] - pred["R6"]) > 0.3
                if differ:
                    for name in pred:
                        worst[name] = max(worst[name], abs(mid - pred[name]))
                print("   %s then %s %7d %3d %6.2f..%5.2f %8.2f %8.2f%s"
                      % (pair[0], pair[1], wi, e2, lo, hi, pred["R7"], pred["R6"], "   <- the rules differ" if differ else ""))
    print("   where the rules differ, the largest distance from the measured boundary: R7 %.2f dB, R6 %.2f dB"
          % (worst["R7"], worst["R6"]))


def part_f():
    print("\nF. every frame of every committed vector, its two voicing bits set each of the four ways, decoded after the")
    print("   file's own frames before it. Which of the four first halves are identical, against what each rule predicts")
    print("   (a voiced sub-frame a at the midpoint pitch, the previous pitch or the frame's own, as in part B).")
    print("   prev pitch: among frames after a voiced sub-frame b, those whose (1,0) first half equals that of a (1,1)")
    print("   frame carrying the previous frame's pitch index.")
    print("   %-22s %7s %9s %9s %12s %11s %11s" % ("file", "frames", "R7 match", "R6 match", "(1,0) as is", "after v. b", "prev pitch"))
    tot = np.zeros(6, int)
    for path in sorted(glob.glob(os.path.join(ROOT, "vectors", "*.c2"))):
        blob = open(path, "rb").read()
        raw = [blob[k:k + 8] for k in range(0, len(blob) - 7, 8)]
        cnt = np.zeros(6, int)
        prev = None
        for k, fr in enumerate(raw):
            f = b.unpack(fr)
            prev_b = prev["v1"] if prev else 0
            same = prev is not None and prev["w"] == f["w"]
            g = groups(raw[:k], fr)
            cnt[0] += 1
            cnt[1] += g == predicted(r7, prev_b, same)
            cnt[2] += g == predicted(r6, prev_b, same)
            cnt[3] += (f["v0"], f["v1"]) == (1, 0)
            if prev_b:
                cnt[4] += 1
                at_prev = b.make_frame(1, 1, prev["w"], f["e"], f["lsp"])
                cnt[5] += np.array_equal(first_half(raw[:k], with_bits(fr, (1, 0))), first_half(raw[:k], at_prev))
            prev = f
        tot += cnt
        print("   %-22s %7d %9d %9d %12d %11d %11d" % ((os.path.basename(path)[:-3],) + tuple(cnt)))
    print("   %-22s %7d %9d %9d %12d %11d %11d" % (("all",) + tuple(tot)))
    print("   R7 gives c2dec's partition on %d of %d frames; R6 on %d. %d of the frames carry (1,0) as encoded."
          % (tot[1], tot[0], tot[2], tot[3]))


if __name__ == "__main__":
    part_a()
    part_b()
    part_c()
    part_d()
    PROBES = [x20.Probe(80, x20.FLAT), x20.Probe(64, [3, 20, 3, 20, 10, 10, 10, 10, 3, 10]),
              x20.Probe(100, [8, 12, 9, 11, 12, 10, 9, 10, 11, 10])]
    part_e(PROBES, x20.MARGIN_DB)
    part_f()
