#!/usr/bin/env python3
"""Summarize and compare QSynEdit token paint/query profile logs.

Pure Python 3 standard library. Reads QINFO logs containing TOKEN_PAINT_PROFILE or
TOKEN_QUERY_PROFILE records, aggregates repeated runs by median, and optionally
compares baseline (--base) against candidate (--candidate) runs.
"""

import argparse
import csv
import statistics
import sys
from collections import defaultdict
from pathlib import Path

PAINT_MARKER = "TOKEN_PAINT_PROFILE,"
QUERY_MARKER = "TOKEN_QUERY_PROFILE,"


def parse_logs(paths):
    paint = defaultdict(list)
    query = defaultdict(list)
    lefts = defaultdict(list)
    for path in paths:
        text = Path(path).read_text(encoding="utf-8", errors="replace")
        for raw in text.splitlines():
            if PAINT_MARKER in raw:
                line = raw[raw.index(PAINT_MARKER):]
                row = next(csv.reader([line]))
                if len(row) != 11:
                    raise ValueError(f"Malformed paint row ({len(row)} fields) in {path}: {raw}")
                _, label, scen, lang, prepared, line_chars, scroll_pct, left_px, mode, samples, median_ms = row
                key = ("paint", scen, lang, int(prepared), int(line_chars), int(scroll_pct), mode)
                paint[key].append(float(median_ms))
                lefts[key].append(float(left_px))
            elif QUERY_MARKER in raw:
                line = raw[raw.index(QUERY_MARKER):]
                row = next(csv.reader([line]))
                if len(row) != 10:
                    raise ValueError(f"Malformed query row ({len(row)} fields) in {path}: {raw}")
                _, label, scen, lang, query_kind, line_chars, pos_pct, runs, avg_us, budget_ms = row
                key = ("query", scen, lang, query_kind, int(line_chars), int(pos_pct))
                query[key].append(float(avg_us))
    paint_med = {k: statistics.median(v) for k, v in paint.items()}
    query_med = {k: statistics.median(v) for k, v in query.items()}
    left_med = {k: statistics.median(v) for k, v in lefts.items()}
    return {"paint": paint_med, "query": query_med, "leftPx": left_med,
            "paintRuns": {k: len(v) for k, v in paint.items()},
            "queryRuns": {k: len(v) for k, v in query.items()}}


def format_key(key):
    if key[0] == "paint":
        _, scen, lang, prepared, _, scroll_pct, mode = key
        return (f"{scen}; {lang}; prep={prepared}; scroll={scroll_pct}%; {mode}")
    _, scen, lang, qkind, _, pos_pct = key
    return (f"{scen}; {lang}; {qkind}; pos={pos_pct}%")


def summarize(base_paths, cand_paths, single_paths, output):
    if single_paths is not None:
        data = parse_logs(single_paths)
        keys = sorted(list(data["paint"].keys()) + list(data["query"].keys()))
        rows_out = []
        lines = ["| metric | scenario | median value | unit | runs | leftPx |",
                 "| --- | --- | ---: | --- | ---: | ---: |"]
        for k in keys:
            if k[0] == "paint":
                val = data["paint"][k]
                unit = "ms"
                runs = data["paintRuns"][k]
                lp = f"{data['leftPx'].get(k, 0):.0f}"
            else:
                val = data["query"][k]
                unit = "us/query"
                runs = data["queryRuns"][k]
                lp = ""
            lines.append(f"| {k[0]} | {format_key(k)} | {val:.4f} | {unit} | {runs} | {lp} |")
            rows_out.append([k[0], format_key(k), len(rows_out), f"{val:.4f}", unit, runs, lp])
        text = "\n".join(lines) + "\n"
        print(text, end="")
        if output:
            with Path(output).open("w", encoding="utf-8", newline="") as f:
                w = csv.writer(f)
                w.writerow(["metric", "key", "index", "value", "unit", "runs", "leftPx"])
                w.writerows(rows_out)
        return 0

    b = parse_logs(base_paths)
    c = parse_logs(cand_paths)
    b_keys = set(b["paint"].keys()) | set(b["query"].keys())
    c_keys = set(c["paint"].keys()) | set(c["query"].keys())
    only_b = sorted(b_keys - c_keys)
    only_c = sorted(c_keys - b_keys)
    if only_b or only_c:
        for k in only_b:
            print(f"WARNING only in base: {format_key(k)}", file=sys.stderr)
        for k in only_c:
            print(f"WARNING only in candidate: {format_key(k)}", file=sys.stderr)

    common = sorted(b_keys & c_keys)
    lines = ["| metric | scenario | base | candidate | speedup | delta |",
             "| --- | --- | ---: | ---: | ---: | ---: |"]
    csv_rows = []
    regressions = 0
    for k in common:
        is_paint = k[0] == "paint"
        bv = (b["paint"] if is_paint else b["query"])[k]
        cv = (c["paint"] if is_paint else c["query"])[k]
        unit = "ms" if is_paint else "us"
        ratio = (bv / cv) if cv > 0 else float("inf")
        delta_pct = ((cv - bv) / bv * 100.0) if bv > 0 else 0.0
        if delta_pct > 5.0:
            regressions += 1
        lines.append(f"| {k[0]} | {format_key(k)} | {bv:.4f} | {cv:.4f} | {ratio:.2f}x | {delta_pct:+.1f}% |")
        csv_rows.append([k[0], format_key(k), f"{bv:.4f}", f"{cv:.4f}", unit,
                         f"{ratio:.4f}", f"{delta_pct:.2f}",
                         b["paintRuns"].get(k, b["queryRuns"].get(k, 0)),
                         c["paintRuns"].get(k, c["queryRuns"].get(k, 0))])

    text = "\n".join(lines) + "\n"
    print(text, end="")
    if output:
        with Path(output).open("w", encoding="utf-8", newline="") as f:
            w = csv.writer(f)
            w.writerow(["metric", "key", "base_value", "candidate_value", "unit",
                        "speedup_ratio", "delta_percent", "base_runs", "candidate_runs"])
            w.writerows(csv_rows)
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="*", help="Log files for single-set summary mode")
    parser.add_argument("--base", nargs="+", help="Baseline log files")
    parser.add_argument("--candidate", nargs="+", help="Candidate log files")
    parser.add_argument("--output", help="Optional CSV output path")
    args = parser.parse_args()

    compare_mode = bool(args.base or args.candidate)
    single_mode = bool(args.logs)
    if compare_mode and single_mode:
        parser.error("Use either positional logs or --base/--candidate, not both")
    if compare_mode and not (args.base and args.candidate):
        parser.error("Both --base and --candidate are required in compare mode")
    if not compare_mode and not single_mode:
        parser.error("Provide log files or --base/--candidate")

    if compare_mode:
        return summarize(args.base, args.candidate, None, args.output)
    return summarize(None, None, args.logs, args.output)


if __name__ == "__main__":
    sys.exit(main())
