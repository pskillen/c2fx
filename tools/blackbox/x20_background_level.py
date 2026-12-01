#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The c2fx Authors
"""x20: the background-level rule of c2dec (spec section 7.1).

c2dec gives some harmonics of a voiced sub-frame a random phase. Which ones depends on the unvoiced sub-frames
decoded before. This script finds the rule from decoded output alone.

The measure. Decode a run of identical voiced frames. A harmonic with a pulse-train phase is a steady sinusoid at
exactly m * f0; one whose phase is redrawn every 10 ms is not. Demodulate the output at m * f0 in 40 ms Hann blocks
z_k and take coherence = |mean z_k| / sqrt(mean |z_k|^2): 1.00 for a steady sinusoid, about 0.2 for a random-phase
one. The amplitude of a steady harmonic is |mean z_k|. All levels are "output dB": 20 log10 of the sinusoid's peak
amplitude in output samples, which is 6.02 dB (the synthesis gain, a factor 2) above the decoder's own amplitude.

The boundary. Across energy indices of the voiced frames, the weakest steady harmonic and the strongest random one
bracket a level, the boundary. It is the decoder's estimate plus the margin.

A. The effect: per-harmonic coherence after quiet and after louder unvoiced frames.
B. Level and margin: unvoiced frames at w0 index 0 (50 Hz), where both sub-frames have 80 harmonics.
   Boundary minus the mean harmonic power, for flat envelopes and for a single resonance at nine places.
C. Sub-frame a of an unvoiced frame has 80 harmonics 50 Hz apart, whatever w0 the frame carries.
D. The step: the boundary after n louder (and n quieter) unvoiced frames; fit of the update factor.
E. The update threshold: the loudest unvoiced level that moves the estimate and the quietest that does not.
F. Which sub-frames update: steady runs of the voicing bit patterns (0,0), (0,1), (1,0), (1,1). A (1,0) frame
   after a voiced sub-frame b is not in a steady run; x22_subframe_a.py has it, and corrects the reading here.
G. The initial estimate: a voiced run on a fresh decoder.
H. Agreement on the committed vectors: the rule, run over each file's own frames, against c2dec's choice for the
   harmonics of every sixth frame with both voicing bits set.

Part H needs vectors/*.c2 from this repository. Runs in a few minutes.
"""
import glob
import os
import numpy as np
import c2bb as b

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
STEP = 50.0 / 32.0          # dB per energy index (spec 3.3)
GAIN_DB = 6.02              # synthesis gain, output over decoder amplitude (spec 6.3)
BLOCK = 320                 # demodulation block, samples
EREF = 22                   # energy index at which harmonic levels are measured
FLAT = [10] * 10
COHERENT, RANDOM = 0.9, 0.6

# The rule as fitted here, in decoder dB (10 log10 of amplitude squared). Part H scores exactly this.
MARGIN_DB = 6.02
THRESH_DB = 40.0
BETA = 0.1
INIT_DB = 0.0
UNVOICED_A_F0 = 50.0


def coherence(seg, f_hz):
    """(coherence, rms level dB, steady level dB) of the sinusoid at f_hz."""
    k = len(seg) // BLOCK
    t = np.arange(k * BLOCK)
    z = np.asarray(seg[:k * BLOCK], float) * np.exp(-2j * np.pi * f_hz * t / b.FS)
    zk = (z.reshape(k, BLOCK) * np.hanning(BLOCK)).sum(axis=1) * 4.0 / BLOCK
    power = float((np.abs(zk) ** 2).mean())
    steady = abs(zk.mean())
    return steady / np.sqrt(power + 1e-12), 10 * np.log10(power + 1e-12), 20 * np.log10(steady + 1e-9)


def probe(pre, wi, lsp, e, nv=50, skip=6):
    """Decode pre, then nv voiced frames; coherence of each harmonic over the voiced run less its first skip frames."""
    pcm = b.decode(list(pre) + [b.make_frame(1, 1, wi, e, lsp)] * nv)
    seg = pcm[(len(pre) + skip) * 160:(len(pre) + nv) * 160]
    f0 = b.w0_hz(wi)
    return [coherence(seg, m * f0) for m in range(1, int(4000 // f0) + 1)]


def harmonic_levels(wi, lsp):
    """Output dB of each harmonic of a voiced frame at energy index EREF, measured after quiet unvoiced frames.

    Returns (levels, steady flags). A harmonic that is random even there is taken from its block power, plus
    1.76 dB for the triangular overlap of independent phases (mean of t^2 + (1-t)^2 is 2/3)."""
    r = probe([b.make_frame(0, 0, wi, 0, lsp)] * 40, wi, lsp, EREF)
    lev = np.array([c[2] if c[0] > COHERENT else c[1] + 1.76 for c in r])
    return lev, np.array([c[0] > COHERENT for c in r])


def mean_power(levels, e):
    """10 log10 of the mean harmonic power at energy index e, from levels measured at EREF."""
    return 10 * np.log10((10 ** (levels / 10)).mean()) + (e - EREF) * STEP


class Probe:
    """A voiced test frame with its harmonic levels known."""

    def __init__(self, wi, lsp):
        self.wi, self.lsp = wi, lsp
        self.levels, self.steady = harmonic_levels(wi, lsp)

    def boundary(self, pre, es=range(0, 30)):
        """(strongest random level, weakest steady level) over the energy indices es, after decoding pre."""
        lo, hi = -99.0, 99.0
        for e in es:
            for m, c in enumerate(probe(pre, self.wi, self.lsp, e)):
                if not self.steady[m]:
                    continue
                x = self.levels[m] + (e - EREF) * STEP
                if c[0] > COHERENT:
                    hi = min(hi, x)
                elif c[0] < RANDOM:
                    lo = max(lo, x)
        return lo, hi


def boundary_all(probes, pre, es=range(0, 30)):
    lo, hi = -99.0, 99.0
    for p in probes:
        l, h = p.boundary(pre, es)
        lo, hi = max(lo, l), min(hi, h)
    return lo, hi


def unvoiced(wi, e, lsp, n, bits=(0, 0)):
    return [b.make_frame(bits[0], bits[1], wi, e, lsp)] * n


def resonance(pos):
    """LSP indices 350 Hz apart with one pair 25 Hz apart: a single resonance (tables of spec 3.4)."""
    def table(j, k):
        return 200 + 50 * (k - 7) if j in (3, 4, 5) and k >= 8 else 25 * (k + 1)
    d = [350.0] * 10
    d[pos + 1] = 25.0
    if pos + 2 < 10:
        d[pos + 2] = 675.0
    return [int(np.argmin([abs(table(j, k) - x) for k in range(32)])) for j, x in enumerate(d)]


def part_a():
    print("A. coherence of each harmonic, w0 index 80 (268.75 Hz), flat envelope, voiced energy index 20")
    lev, _ = harmonic_levels(80, FLAT)
    print("   level, output dB : " + " ".join("%5.1f" % (x - 2 * STEP) for x in lev))
    for eu in (0, 8, 12, 16, 20, 24):
        r = probe(unvoiced(80, eu, FLAT, 60), 80, FLAT, 20, nv=60, skip=10)
        print("   after unvoiced e=%2d: " % eu + " ".join("%5.2f" % c[0] for c in r))
    print("   The strongest random harmonic rises with the unvoiced energy index up to 20; index 24 leaves the")
    print("   estimate alone (part E).")


def part_b(probes):
    print("\nB. level and margin: 60 unvoiced frames at w0 index 0 (50 Hz) and energy index 6, then the probes")
    print("   %-34s %9s %9s %9s %9s   %s" % ("unvoiced envelope", "mean pow", "sum", "mean dB", "max", "boundary"))
    rows = []
    cases = [("flat", FLAT), ("flat 2", [8, 12, 9, 11, 12, 10, 9, 10, 11, 10])]
    cases += [("resonance %d" % p, resonance(p)) for p in range(9)]
    for name, lsp in cases:
        lev, _ = harmonic_levels(0, lsp)
        lev = lev + (6 - EREF) * STEP
        p = 10 ** (lev / 10)
        lo, hi = boundary_all(probes, unvoiced(0, 6, lsp, 60))
        mid = 0.5 * (lo + hi)
        stats = (10 * np.log10(p.mean()), 10 * np.log10(p.sum()), lev.mean(), lev.max())
        rows.append([mid - s for s in stats])
        print("   %-34s %9.2f %9.2f %9.2f %9.2f   %.2f..%.2f" % ((name,) + stats + (lo, hi)))
    rows = np.array(rows)
    print("   boundary minus each statistic, mean and spread over the %d envelopes:" % len(rows))
    for k, name in enumerate(("mean harmonic power", "sum of harmonic powers", "mean of dB", "strongest harmonic")):
        print("     %-24s %+6.2f dB, spread %.2f dB" % (name, rows[:, k].mean(), rows[:, k].max() - rows[:, k].min()))
    margin = rows[:, 0].mean()
    print("   MARGIN: a voiced harmonic is random under the estimate plus %.2f dB (the mean harmonic power fits)" % margin)
    return margin


def part_c(probes, margin):
    print("\nC. sub-frame a of an unvoiced frame")
    print("   C1. spectrum between the harmonics, w0 index 120 (378 Hz), 800 frames:")
    for bits, name in (((0, 0), "unvoiced"), ((1, 1), "voiced")):
        x = b.decode(unvoiced(120, 0, FLAT, 40) + unvoiced(120, 20, FLAT, 800, bits))[48 * 160:].astype(float)
        n = 1600
        k = len(x) // n
        psd = (np.abs(np.fft.rfft(x[:k * n].reshape(k, n) * np.hanning(n), axis=1)) ** 2).mean(axis=0)
        f0 = b.w0_hz(120)
        at = lambda f: 10 * np.log10(psd[int(round(f / 5)) - 2:int(round(f / 5)) + 3].mean())
        print("       %-8s at 2*f0 %.1f dB, midway to 3*f0 %.1f dB (down %.1f dB)"
              % (name, at(2 * f0), at(2.5 * f0), at(2 * f0) - at(2.5 * f0)))
    print("       A harmonic whose phase changes every 10 ms under 20 ms triangles is more than 40 dB down midway.")
    print("   C2. boundary after 60 unvoiced frames (energy index 8), against two readings of sub-frame a:")
    print("       own: a has the frame's w0. 50 Hz: a has 80 harmonics 50 Hz apart. Sub-frame b has the frame's w0.")
    print("       own/80: the sum of the frame's own harmonic powers over 80, a stand-in that needs no second envelope.")
    print("       The settled estimate is (0.9 * a + b) / 1.9 for a step of 0.1 (part D).")
    print("       %8s %4s %12s %12s %12s %14s" % ("w0 index", "L", "boundary", "own, error", "50 Hz, error", "own/80, error"))
    lev0, _ = harmonic_levels(0, FLAT)
    errs = []
    for wu in (37, 50, 64, 80, 100, 120, 127):
        levb, _ = harmonic_levels(wu, FLAT)
        lb = mean_power(levb, 8)
        la = mean_power(lev0, 8)
        lo, hi = boundary_all(probes, unvoiced(wu, 8, FLAT, 60))
        mid = 0.5 * (lo + hi)
        e_own = mid - (lb + margin)
        e_50 = mid - ((0.9 * la + lb) / 1.9 + margin)
        la_own = lb + 10 * np.log10(len(levb) / 80.0)
        e_sum = mid - ((0.9 * la_own + lb) / 1.9 + margin)
        errs.append((e_own, e_50, e_sum))
        print("       %8d %4d %5.2f..%5.2f %12.2f %12.2f %14.2f" % (wu, len(levb), lo, hi, e_own, e_50, e_sum))
    errs = np.array(errs)
    print("       rms error: own %.2f dB, 50 Hz %.2f dB, own/80 %.2f dB"
          % (b.rms(errs[:, 0]), b.rms(errs[:, 1]), b.rms(errs[:, 2])))


def step_model(start, target, n, beta, power_domain=False):
    """Estimate after n frames at target, from a settled start; the first sub-frame a is at the dB midpoint."""
    bg = start
    levels = [0.5 * (start + target)] + [target] * (2 * n - 1) if n else []
    for lev in levels:
        if power_domain:
            bg = 10 * np.log10((1 - beta) * 10 ** (bg / 10) + beta * 10 ** (lev / 10))
        else:
            bg += beta * (lev - bg)
    return bg


def part_d(probes, margin):
    print("\nD. the step: 60 unvoiced frames at energy index e1, n at e2, then the probes (w0 index 0, flat)")
    lev0, _ = harmonic_levels(0, FLAT)
    data = []
    for e1, e2 in ((4, 14), (14, 4)):
        for n in (0, 1, 2, 3, 4, 5, 6, 8, 10):
            lo, hi = boundary_all(probes, unvoiced(0, e1, FLAT, 60) + unvoiced(0, e2, FLAT, n))
            data.append((mean_power(lev0, e1), mean_power(lev0, e2), n, 0.5 * (lo + hi)))
            print("   e1 %2d e2 %2d n %2d: boundary %.2f..%.2f, moved %+.2f dB of %+.2f"
                  % (e1, e2, n, lo, hi, 0.5 * (lo + hi) - data[-1][0] - margin, data[-1][1] - data[-1][0]))

    def err(beta, power_domain=False):
        return b.rms([mid - margin - step_model(s, t, n, beta, power_domain) for s, t, n, mid in data])
    grid = np.arange(0.06, 0.1601, 0.002)
    best = grid[int(np.argmin([err(x) for x in grid]))]
    ok = [x for x in grid if err(x) < 2 * err(best)]
    print("   update in dB, estimate += beta * (level - estimate), once per unvoiced sub-frame:")
    print("     best beta %.3f (rms %.2f dB); within twice that error: %.3f to %.3f" % (best, err(best), ok[0], ok[-1]))
    for x, name in ((0.1, "0.1"), (0.125, "1/8"), (1 / 16.0, "1/16")):
        print("     beta %-5s rms %.2f dB" % (name, err(x)))
    print("   the same update on linear power instead: best rms %.2f dB" % min(err(x, True) for x in grid))
    print("   STEP: beta = %.3f" % best)


def part_e(probes, margin):
    print("\nE. the threshold: 60 unvoiced frames at energy index 2, 10 at e2, then the probes (w0 index 0)")
    rng = np.random.default_rng(20)
    sets = [FLAT, [8, 12, 9, 11, 12, 10, 9, 10, 11, 10]] + [[int(x) for x in rng.integers(8, 13, 10)] for _ in range(10)]
    moved, held = -99.0, 99.0
    for lsp in sets:
        lev0, _ = harmonic_levels(0, lsp)
        for e2 in range(16, 27):
            level = mean_power(lev0, e2)
            if not 43.5 < level < 48.0:
                continue
            lo, hi = boundary_all(probes[:1], unvoiced(0, 2, lsp, 60) + unvoiced(0, e2, lsp, 10))
            start = mean_power(lev0, 2) + margin
            follows = 0.5 * (lo + hi) > 0.5 * (start + level + margin)
            if follows:
                moved = max(moved, level)
            else:
                held = min(held, level)
            print("   lsp %s e2 %2d level %.2f: boundary %.2f..%.2f (start %.2f, level + margin %.2f): %s"
                  % ("".join("%x" % x for x in lsp), e2, level, lo, hi, start, level + margin,
                     "moves" if follows else "holds"))
    print("   THRESHOLD: a sub-frame updates the estimate at %.2f output dB and not at %.2f:" % (moved, held))
    print("   between %.2f and %.2f decoder dB (synthesis gain %.2f dB)" % (moved - GAIN_DB, held - GAIN_DB, GAIN_DB))


def part_f(probes, margin):
    print("\nF. which sub-frames update: 60 unvoiced frames (energy index 4), 10 frames of a bit pattern at index 14,")
    print("   then the probes; w0 index 80, flat. Predictions use 80 harmonics for an unvoiced sub-frame a.")
    lev0, _ = harmonic_levels(0, FLAT)
    levb, _ = harmonic_levels(80, FLAT)
    la = lambda e: mean_power(lev0, e)
    lb = lambda e: mean_power(levb, e)
    start = (0.9 * la(4) + lb(4)) / 1.9

    def run(a_updates, b_updates):
        bg = start
        for k in range(10):
            if a_updates:
                bg += BETA * ((la(9) if k == 0 else la(14)) - bg)
            if b_updates:
                bg += BETA * (lb(14) - bg)
        return bg + margin
    for bits, a_up, b_up in (((0, 0), 1, 1), ((0, 1), 1, 0), ((1, 0), 1, 1), ((1, 1), 0, 0)):
        lo, hi = boundary_all(probes, unvoiced(80, 4, FLAT, 60) + unvoiced(80, 14, FLAT, 10, bits))
        print("   bits %s: boundary %.2f..%.2f; predicted if a %s and b %s: %.2f; if a counted only with bit 0 clear: %.2f"
              % (bits, lo, hi, "updates" if a_up else "does not", "updates" if b_up else "does not",
                 run(a_up, b_up), run(not bits[0], not bits[1])))
    same = np.array_equal(b.decode(unvoiced(80, 14, FLAT, 50, (1, 0))), b.decode(unvoiced(80, 14, FLAT, 50)))
    print("   50 frames of (1,0) decode to the same samples as 50 frames of (0,0): %s" % same)
    lo, hi = boundary_all(probes, unvoiced(80, 14, FLAT, 60) + unvoiced(80, 4, FLAT, 10, (1, 1)))
    print("   voiced frames quieter than the estimate do not lower it: boundary %.2f..%.2f, settled value %.2f"
          % (lo, hi, (0.9 * la(14) + lb(14)) / 1.9 + margin))
    lo, hi = boundary_all(probes, unvoiced(80, 4, FLAT, 60), es=(0, 2, 4))
    lo2, hi2 = boundary_all(probes, unvoiced(80, 4, FLAT, 60), es=(24, 26, 28))
    print("   the first voiced frame after unvoiced ones does not update: boundary from quiet probes %.2f..%.2f,"
          " from loud probes %.2f..%.2f" % (lo, hi, lo2, hi2))


def part_g(probes, margin):
    print("\nG. the initial estimate: voiced frames on a fresh decoder")
    lo, hi = boundary_all(probes, [])
    print("   boundary %.2f..%.2f output dB; less the margin and the synthesis gain: %.2f..%.2f decoder dB"
          % (lo, hi, lo - margin - GAIN_DB, hi - margin - GAIN_DB))
    lo, hi = boundary_all(probes, unvoiced(0, 28, FLAT, 20))
    print("   after 20 unvoiced frames over the threshold (energy index 28): %.2f..%.2f (one start-up sub-frame is under it)"
          % (lo, hi))


# ---------------------------------------------------------------------------
# Part H: the rule run over real frame sequences. The envelope chain is the spec's (6.1, 6.2), as in x19.

GAMMA, PF_BETA, OFFSET_E20, EPS = 0.6, 0.275, 27.63, 1e-6


def chain_levels(lsp_hz, f0, e):
    """Output dB of harmonics 1..L for LSPs in Hz, pitch f0 and a (fractional) energy index."""
    a = b.lsp_to_lpc(lsp_hz)
    fr = np.arange(256) * b.FS / 512.0
    a1 = np.abs(b.aresp(a, fr)) ** 2 + EPS
    a2 = np.abs(b.aresp(a, fr, GAMMA)) ** 2
    p0 = 1.0 / a1
    p = p0 * (a2 / a1) ** PF_BETA
    p = p * (p0.sum() + 1e-4) / (p.sum() + 1e-4)
    p[:64] *= 1.96
    r = f0 * 512.0 / b.FS
    out = []
    for m in range(1, int(4000 // f0) + 1):
        lo = int(np.floor((m - 0.5) * r + 0.5))
        hi = min(int(np.floor((m + 0.5) * r + 0.5)), 256)
        out.append(p[lo:hi].sum() if hi > lo else 1e-12)
    pw = np.array(out)
    if f0 < 150:
        pw[0] *= 0.032 ** 2
    return 10 * np.log10(pw) + OFFSET_E20 + STEP * (e - 20)


def level_db(lsp_hz, f0, e):
    """Mean harmonic power of a sub-frame, decoder dB."""
    return 10 * np.log10((10 ** (chain_levels(lsp_hz, f0, e) / 10)).mean()) - GAIN_DB


def track(frames):
    """The estimate (decoder dB) after each frame of a list of unpacked frames, by the fitted rule.

    Sub-frame a is unvoiced unless bit 0 is set and a neighbor is voiced (bit 1, or the previous frame's bit 1):
    the rule of x22_subframe_a.py. Until spec revision 7 this function had "unless both bits are set"."""
    bg = INIT_DB
    prev_lsp = np.arange(10) * 4000.0 / 11.0
    prev_e = 0.0
    prev_v = 0
    out = []
    for f in frames:
        lsp = b.lsp_hz_from_indices(f["lsp"])
        if not (f["v0"] and (f["v1"] or prev_v)):
            lev = level_db(0.5 * (prev_lsp + lsp), UNVOICED_A_F0, 0.5 * (prev_e + f["e"]))
            if lev < THRESH_DB:
                bg += BETA * (lev - bg)
        if not f["v1"]:
            lev = level_db(lsp, b.w0_hz(f["w"]), f["e"])
            if lev < THRESH_DB:
                bg += BETA * (lev - bg)
        prev_lsp, prev_e, prev_v = lsp, float(f["e"]), f["v1"]
        out.append(bg)
    return out


def part_h():
    print("\nH. the rule against c2dec on the committed vectors (every sixth frame with both voicing bits set)")
    print("   A frame's harmonics are read from 40 repeats of it decoded after the file's frames up to it.")
    print("   clear: the rule's level for the harmonic is more than 2 dB from estimate + margin.")
    print("   %-22s %7s %10s %12s %12s %14s %12s" % ("file", "frames", "harmonics", "c2dec random", "rule agrees",
                                                      "never-random", "clear agree"))
    tot = np.zeros(6)
    for path in sorted(glob.glob(os.path.join(ROOT, "vectors", "*.c2"))):
        blob = open(path, "rb").read()
        raw = [blob[k:k + 8] for k in range(0, len(blob) - 7, 8)]
        fr = [b.unpack(x) for x in raw]
        bg = track(fr)
        cnt = np.zeros(6)
        for k in range(0, len(fr), 6):
            f = fr[k]
            if not (f["v0"] and f["v1"]):
                continue
            pcm = b.decode(raw[:k + 1] + [raw[k]] * 40)
            seg = pcm[(k + 7) * 160:(k + 41) * 160]
            if np.abs(pcm[k * 160:]).max() > 20000:
                continue                      # near the overload of spec 6.3, where levels are not the chain's
            f0 = b.w0_hz(f["w"])
            lev = chain_levels(b.lsp_hz_from_indices(f["lsp"]), f0, f["e"]) - GAIN_DB
            cnt[0] += 1
            for m in range(1, len(lev) + 1):
                c = coherence(seg, m * f0)[0]
                if RANDOM <= c <= COHERENT:
                    continue
                is_random = c < RANDOM
                says_random = lev[m - 1] < bg[k] + MARGIN_DB
                clear = abs(lev[m - 1] - bg[k] - MARGIN_DB) > 2.0
                cnt[1] += 1
                cnt[2] += is_random
                cnt[3] += is_random == says_random
                cnt[4] += clear
                cnt[5] += clear and is_random == says_random
        tot += cnt
        if cnt[1]:
            print("   %-22s %7d %10d %11.1f%% %11.1f%% %13.1f%% %11.1f%%"
                  % (os.path.basename(path)[:-3], cnt[0], cnt[1], 100 * cnt[2] / cnt[1], 100 * cnt[3] / cnt[1],
                     100 * (1 - cnt[2] / cnt[1]), 100 * cnt[5] / max(cnt[4], 1)))
    print("   %-22s %7d %10d %11.1f%% %11.1f%% %13.1f%% %11.1f%%   (%d clear)"
          % ("all", tot[0], tot[1], 100 * tot[2] / tot[1], 100 * tot[3] / tot[1], 100 * (1 - tot[2] / tot[1]),
             100 * tot[5] / tot[4], tot[4]))


if __name__ == "__main__":
    part_a()
    PROBES = [Probe(80, FLAT), Probe(64, [3, 20, 3, 20, 10, 10, 10, 10, 3, 10]), Probe(100, [8, 12, 9, 11, 12, 10, 9, 10, 11, 10])]
    M = part_b(PROBES)
    part_c(PROBES, M)
    part_d(PROBES, M)
    part_e(PROBES, M)
    part_f(PROBES, M)
    part_g(PROBES, M)
    part_h()
