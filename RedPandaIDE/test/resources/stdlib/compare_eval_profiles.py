#!/usr/bin/env python3
import argparse
import json
import re
import statistics
from pathlib import Path

PATTERNS = {
    "operator": re.compile(r"STDLIB_OPERATOR_ORDER_EVAL\s+(\w+)\s+(\d+)"),
    "container": re.compile(r"STDLIB_CONTAINER_EVAL_CSV,([^,]+),(\d+)"),
    "algorithm": re.compile(r"STDLIB_ALGORITHM_EVAL_CSV,([^,]+),(\d+)"),
}


def summarize(paths, pattern):
    samples = {}
    for path in paths:
        text = path.read_text(encoding="utf-8", errors="replace")
        for match in pattern.finditer(text):
            samples.setdefault(match.group(1), []).append(int(match.group(2)))
    if not samples:
        raise ValueError("No evaluation samples found")
    return {
        name: {
            "runs": len(values),
            "medianNs": statistics.median(values),
            "minNs": min(values),
            "maxNs": max(values),
            "samplesNs": values,
        }
        for name, values in sorted(samples.items())
    }


def main():
    parser = argparse.ArgumentParser(description="Compare resolver evaluation profiles")
    parser.add_argument("--kind", choices=sorted(PATTERNS), default="operator")
    parser.add_argument("--baseline", type=Path, nargs="+", required=True)
    parser.add_argument("--candidate", type=Path, nargs="+", required=True)
    args = parser.parse_args()
    pattern = PATTERNS[args.kind]
    baseline = summarize(args.baseline, pattern)
    candidate = summarize(args.candidate, pattern)
    if baseline.keys() != candidate.keys():
        raise ValueError("Baseline and candidate scenarios differ")
    scenarios = {}
    for name in baseline:
        before = baseline[name]["medianNs"]
        after = candidate[name]["medianNs"]
        scenarios[name] = {
            "baseline": baseline[name],
            "candidate": candidate[name],
            "deltaNs": after - before,
            "deltaPercent": (after - before) * 100.0 / before,
        }
    baseline_total = sum(value["medianNs"] for value in baseline.values())
    candidate_total = sum(value["medianNs"] for value in candidate.values())
    result = {
        "scenarios": scenarios,
        "medianTotalNs": {
            "baseline": baseline_total,
            "candidate": candidate_total,
            "deltaNs": candidate_total - baseline_total,
            "deltaPercent": (candidate_total - baseline_total) * 100.0 / baseline_total,
        },
    }
    print(json.dumps(result, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
