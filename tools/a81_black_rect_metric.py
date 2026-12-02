#!/usr/bin/env python3
"""Measure centre-region solid black runs in EFB BMPs (A81 outdoor defect)."""
from __future__ import annotations

import json
import sys
from pathlib import Path

import numpy as np
from PIL import Image


def analyse(path: Path, thr: int = 8):
    im = np.asarray(Image.open(path).convert("RGB"))
    h, w = im.shape[:2]
    cy0, cy1 = h // 4, 3 * h // 4
    cx0, cx1 = w // 4, 3 * w // 4
    c = im[cy0:cy1, cx0:cx1]
    dark = c.max(axis=2) <= thr
    # longest black run across centre rows
    best = (0, 0, 0, 0)  # len, x0, y, y1
    y = cy0
    while y < cy1:
        row = (im[y].max(axis=1) <= thr)
        cur = 0
        start = 0
        for i, v in enumerate(row):
            if v:
                if cur == 0:
                    start = i
                cur += 1
                if cur > best[0] and cx0 <= start <= cx1:
                    # measure vertical extent of this run
                    y1 = y
                    while y1 + 1 < h and (im[y1 + 1, start : start + cur].max(axis=1) <= thr).all():
                        y1 += 1
                    best = (cur, start, y, y1)
            else:
                cur = 0
        y += 4
    return {
        "path": str(path),
        "size": [w, h],
        "mean": float(im.mean()),
        "center_dark_pct": float(dark.mean() * 100),
        "best_run_w": best[0],
        "best_run_x0": best[1],
        "best_run_y0": best[2],
        "best_run_y1": best[3],
        "best_run_h": max(0, best[3] - best[2] + 1) if best[0] else 0,
        "has_rect": best[0] >= 80 and (best[3] - best[2] + 1) >= 40,
    }


def main():
    paths = [Path(p) for p in sys.argv[1:]]
    if not paths:
        print("usage: a81_black_rect_metric.py <bmp...>", file=sys.stderr)
        return 1
    any_rect = False
    for p in paths:
        if not p.exists():
            print(f"missing {p}")
            continue
        r = analyse(p)
        any_rect = any_rect or r["has_rect"]
        print(json.dumps(r))
    return 2 if any_rect else 0


if __name__ == "__main__":
    raise SystemExit(main())
