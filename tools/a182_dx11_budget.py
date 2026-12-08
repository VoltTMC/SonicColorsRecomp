#!/usr/bin/env python3
"""A182: per-unique-XFB DX11 budget ledger from a matched Vulkan run log.

Parses status/perf unique_xfb + draws/xfb windows and last A5e/A104/A162/A136
present lines. Normalizes cumulative PROF ms by unique XFB count estimate
(draws / median draws-per-xfb in window) when possible.

Usage:
  /usr/bin/python3 tools/a182_dx11_budget.py out/a154_phase/s3_a182_prof.log
"""
from __future__ import annotations

import re
import statistics as st
import sys
from pathlib import Path

A4A = {
    "mid_unique": 60.0,
    "mid_draws": 670,
    "flush_ms": 2.1,
    "present_ms": 0.05,
}


def last_float(text: str, pat: str) -> float | None:
    ms = list(re.finditer(pat, text))
    return float(ms[-1].group(1)) if ms else None


def window_samples(lines: list[str], lo: int, hi: int) -> list[tuple[float, int]]:
    out = []
    seen = set()
    for l in lines:
        m = re.search(r"unique_xfb ([\d.]+).*draws/xfb (\d+)", l)
        if not m:
            continue
        u, d = float(m.group(1)), int(m.group(2))
        key = (round(u, 1), d)
        if key in seen:
            continue
        seen.add(key)
        if lo <= d <= hi:
            out.append((u, d))
    return out


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: a182_dx11_budget.py <run.log>", file=sys.stderr)
        return 2
    path = Path(sys.argv[1])
    text = path.read_text(errors="replace")
    lines = text.splitlines()

    mid = window_samples(lines, 650, 950)
    heavy = window_samples(lines, 2000, 10_000_000)
    light = window_samples(lines, 0, 649)

    def med_u(xs: list[tuple[float, int]]) -> float | None:
        return st.median([u for u, _ in xs]) if xs else None

    print(f"A182 ledger: {path}")
    print(f"  A4A mid target: unique>={A4A['mid_unique']} @~{A4A['mid_draws']} draws "
          f"Flush~{A4A['flush_ms']}ms Present~{A4A['present_ms']}ms")
    print(f"  light(<650): n={len(light)} med_unique={med_u(light)}")
    print(f"  mid(650-950): n={len(mid)} med_unique={med_u(mid)} samples={mid[:8]}")
    print(f"  heavy(>=2000): n={len(heavy)} med_unique={med_u(heavy)}")

    # Cumulative present counters (last dump).
    draws = last_float(text, r"A162-present:.*draws=(\d+)")
    thin_seal = last_float(text, r"thinSealMs=([\d.]+)")
    thin_exec = last_float(text, r"thinExecMs=([\d.]+)")
    submit_seal = last_float(text, r"submitSealMs=([\d.]+)")
    assemble = last_float(text, r"assembleMs=([\d.]+)")
    exec_ms = last_float(text, r"execMs=([\d.]+).*draws=")
    thin_pct = last_float(text, r"thinPct=([\d.]+)%")
    bp = last_float(text, r"catMs cp=[\d.]+ xfImm=[\d.]+ xfIdx=[\d.]+ bp=([\d.]+)")
    dl = last_float(text, r" bp=[\d.]+ dl=([\d.]+)")
    draw_cat = last_float(text, r" dl=[\d.]+ draw=([\d.]+)")
    bp_onbp = last_float(text, r"bpOnBpMs=([\d.]+)")
    bp_flush = last_float(text, r"bpFlushMs=([\d.]+)")
    draw_flush = last_float(text, r"A136-present:.*drawFlushMs=([\d.]+)")
    present_wait = last_float(text, r"A136-present:.*presentWaitMs=([\d.]+)")
    # Some logs only have A4n presentWait.
    if present_wait is None:
        present_wait = last_float(text, r"presentWaitMs=([\d.]+)")
    if draw_flush is None:
        draw_flush = last_float(text, r"drawFlushMs=([\d.]+)")

    # Est unique XFBs from mid/heavy median draws.
    dpx = None
    if mid:
        dpx = st.median([d for _, d in mid])
    elif heavy:
        dpx = st.median([d for _, d in heavy])
    xfb_est = (draws / dpx) if (draws and dpx and dpx > 0) else None

    def per_xfb(ms: float | None) -> str:
        if ms is None or not xfb_est:
            return "n/a"
        return f"{ms / xfb_est:.3f}"

    print(f"  est_xfb_from_draws={xfb_est and round(xfb_est) or 'n/a'} "
          f"(draws={draws} / dpx={dpx})")
    print("  per-XFB est (cumulative/est_xfb):")
    rows = [
        ("Flush thinSeal", thin_seal),
        ("Flush thinExec", thin_exec),
        ("Flush submitSeal", submit_seal),
        ("Flush assemble", assemble),
        ("Flush exec(miss)", exec_ms),
        ("nest bp cat", bp),
        ("nest dl cat", dl),
        ("nest draw cat", draw_cat),
        ("bpOnBp", bp_onbp),
        ("bpFlush", bp_flush),
        ("drawFlush", draw_flush),
        ("presentWait", present_wait),
    ]
    ranked = []
    for name, ms in rows:
        px = (ms / xfb_est) if (ms is not None and xfb_est) else None
        print(f"    {name:18s} cumMs={ms}  perXfbMs={per_xfb(ms)}")
        if px is not None:
            ranked.append((px, name, ms))
    ranked.sort(reverse=True)
    print("  ranked exclusive (est per-XFB):")
    for px, name, ms in ranked[:8]:
        print(f"    {px:7.3f} ms  {name}  (cum {ms:.1f})")
    if thin_pct is not None:
        print(f"  thinPct={thin_pct}%")

    mid_med = med_u(mid)
    gate = "PASS" if (mid_med is not None and mid_med >= 59.95) else "FAIL"
    print(f"  mid>=60 gate: {gate} (med={mid_med})")
    return 0 if path.exists() else 1


if __name__ == "__main__":
    raise SystemExit(main())
