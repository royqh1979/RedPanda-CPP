#!/usr/bin/env python3
"""Build and interleave A/B search/refactor microbenchmarks against a baseline git commit.

Requires Python 3 (standard library only) and an existing Qt5 Release CMake build that
already built `test-file-search` (used for compiler flags and static link libraries).
The baseline sources are extracted via `git show <baseline>:<path>` into --work-dir, so
the repository working tree is never stashed, switched, or modified.
"""

import argparse
import json
import os
import pathlib
import re
import shlex
import shutil
import statistics
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[4]

FSE_REL = pathlib.Path("RedPandaIDE/src/search/filesearchengine.cpp")
SEARCHER_DIR = pathlib.Path("libs/qsynedit/qsynedit/searcher")


def run_checked(cmd, cwd, env, label):
    proc = subprocess.run(cmd, cwd=str(cwd), env=env, capture_output=True, text=True)
    if proc.returncode != 0:
        sys.stderr.write(f"[{label}] failed ({proc.returncode}):\n{proc.stderr[-4000:]}\n")
        raise SystemExit(1)
    return proc.stdout


def load_compile_config(repo, build_dir, baseline):
    tf = build_dir / "RedPandaIDE" / "CMakeFiles" / "test-file-search.dir"
    flags_text = (tf / "flags.make").read_text(encoding="utf-8")
    defines = shlex.split(re.search(r"^CXX_DEFINES = (.*)$", flags_text, re.M).group(1).strip())
    inc_args = [s.replace('"', "") for s in (tf / "includes_CXX.rsp").read_text(encoding="utf-8").split()]
    m = re.search(r"compile CXX with (\S+)", flags_text)
    compiler = m.group(1) if m else "c++"
    return tf, compiler, defines, inc_args


def git_show(repo, commit, rel):
    return subprocess.check_output(["git", "show", f"{commit}:{rel.as_posix()}"], cwd=str(repo))


def build_side(repo, out_dir, tf, compiler, defines, inc_args, side, baseline, work_env):
    work = out_dir / f"work_{side}"
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True)
    is_after = side == "after"
    old_src = work / "old_src"
    old_inc = work / "old_inc" / "qsynedit" / "searcher"
    old_src.mkdir()
    old_inc.mkdir(parents=True)

    searcher_files = ["basicsearcher.h", "baseseacher.h", "regexsearcher.h"]
    searcher_cpps = ["basicsearcher.cpp", "baseseacher.cpp", "regexsearcher.cpp"]

    if is_after:
        fse_cpp = repo / FSE_REL
        searcher_cpps_abs = [repo / SEARCHER_DIR / c for c in searcher_cpps]
        extra_inc = [
            "-I" + str(repo / "libs" / "qsynedit"),
            "-I" + str(repo / "RedPandaIDE" / "src" / "search"),
        ]
        bench_inc = extra_inc
        after_def = ["-DAFTER_BUILD"]
    else:
        fse_bytes = git_show(repo, baseline, FSE_REL)
        (old_src / "filesearchengine.cpp").write_bytes(fse_bytes)
        (old_src / "filesearchengine.h").write_bytes(git_show(repo, baseline, FSE_REL.with_suffix(".h")))
        for h in searcher_files:
            data = git_show(repo, baseline, SEARCHER_DIR / h)
            (old_src / h).write_bytes(data)
            (old_inc / h).write_bytes(data)
        for c in searcher_cpps:
            (old_src / c).write_bytes(git_show(repo, baseline, SEARCHER_DIR / c))
        fse_cpp = old_src / "filesearchengine.cpp"
        searcher_cpps_abs = [old_src / c for c in searcher_cpps]
        extra_inc = ["-I" + str(work / "old_inc"), "-I" + str(old_src)]
        bench_inc = extra_inc
        after_def = []

    objs = []
    bench_src = pathlib.Path(__file__).resolve().parent / "bench.cpp"
    sources = [fse_cpp] + searcher_cpps_abs + [bench_src]
    for idx, src in enumerate(sources):
        obj = work / f"obj_{idx}.o"
        cmd = [compiler] + defines + after_def + bench_inc + inc_args + [
            "-O2", "-std=gnu++17", "-c", str(src), "-o", str(obj)]
        run_checked(cmd, work, work_env, f"compile {side} {src.name}")
        objs.append(obj)

    off_imports = list(tf.rglob("*Offscreen*_Import.cpp.obj"))
    link_cmd = [compiler, "-O2", "-o", str(work / "bench.exe")] + [str(o) for o in objs]
    if off_imports:
        link_cmd.append(str(off_imports[0]))
    link_cmd.append("@" + str(tf / "linkLibs.rsp"))
    link_cwd = tf.parent.parent  # rsp contains paths relative to <build>/RedPandaIDE
    run_checked(link_cmd, link_cwd, work_env, f"link {side}")
    return work / "bench.exe"


def parse_line(line):
    parts = line.split()
    values = {}
    for tok in parts[1:]:
        if "=" in tok:
            k, v = tok.split("=", 1)
            try:
                values[k] = float(v)
            except ValueError:
                pass
    return parts[0], values


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--build-dir", required=True, help="Release CMake build dir with test-file-search built")
    ap.add_argument("--baseline", default="c82643f1", help="Baseline git commit for before A/B")
    ap.add_argument("--work-dir", required=True, help="Temporary directory for exes and logs")
    ap.add_argument("--repo-root", default=str(ROOT), help="Repository root (default: script root)")
    ap.add_argument("--rounds", type=int, default=5, help="Interleaved A/B rounds (default 5)")
    args = ap.parse_args()

    repo = pathlib.Path(args.repo_root).resolve()
    build_dir = pathlib.Path(args.build_dir).resolve()
    out_dir = pathlib.Path(args.work_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    tf, compiler, defines, inc_args = load_compile_config(repo, build_dir, args.baseline)
    work_env = dict(os.environ)
    work_env["QT_QPA_PLATFORM"] = "offscreen"
    work_env["QT_FORCE_STDERR_LOGGING"] = "1"

    print("building baseline and after executables...")
    exes = {
        "before": build_side(repo, out_dir, tf, compiler, defines, inc_args, "before", args.baseline, work_env),
        "after": build_side(repo, out_dir, tf, compiler, defines, inc_args, "after", args.baseline, work_env),
    }

    samples = {"before": {}, "after": {}}
    raw_log_lines = []
    for r in range(args.rounds):
        for side in ("before", "after"):
            for mode in ("search", "progress", "base"):
                out = run_checked([str(exes[side]), mode], out_dir, work_env, f"{side} {mode}")
                raw_log_lines.append(f"[{r} {side} {mode}]\n{out}")
                for line in out.splitlines():
                    tag, values = parse_line(line)
                    samples[side].setdefault(tag, []).append(values)

    (out_dir / "raw.txt").write_text("\n".join(raw_log_lines), encoding="utf-8")
    summary = {}
    for tag in samples["after"]:
        keys = sorted(samples["after"][tag][0].keys())
        summary[tag] = {}
        for k in keys:
            b = statistics.median(s[k] for s in samples["before"].get(tag, []) if k in s)
            a = statistics.median(s[k] for s in samples["after"][tag] if k in s)
            delta = ((a - b) / b * 100.0) if b else 0.0
            summary[tag][k] = {"before": b, "after": a, "deltaPct": delta}
            print(f"{tag:10s} {k:14s} before={b:10.3f} after={a:10.3f} delta={delta:+6.2f}%")

    for side in ("before", "after"):
        o = statistics.median(s["oldMs"] for s in samples[side].get("BASE", []) if "oldMs" in s)
        n = statistics.median(s["newMs"] for s in samples[side].get("BASE", []) if "newMs" in s)
        if o:
            print(f"BASE in-process [{side}] baseCommandOld={o:.3f}ms baseCommandNew={n:.3f}ms delta={(n - o) / o * 100.0:+.2f}%")

    (out_dir / "summary.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(f"raw logs and summary.json written to {out_dir}")


if __name__ == "__main__":
    main()
