"""Build and optionally A/B-run auto_indent_lineflags_bench.cpp against existing CMake build trees.

Temporarily registers the probe target in libs/qsynedit/CMakeLists.txt, builds it, and restores
CMakeLists.txt byte-identical in a finally block (also reconfigures to drop the temporary target).
For A/B (--baseline-build-dir given), builds two target names so BASE and CAND executables coexist
and runs them alternating in each round. Reports medians and CAND/BASE ratios.
"""

import argparse
import os
from pathlib import Path
import statistics
import subprocess
import sys

sys.stdout.reconfigure(encoding="utf-8")


def find_repo_root(start: Path) -> Path:
    for candidate in [start, *start.parents]:
        cm = candidate / "CMakeLists.txt"
        if cm.is_file() and "RedPanda" in cm.read_text(encoding="utf-8", errors="ignore"):
            return candidate
    raise RuntimeError(f"Cannot locate RedPanda repo root from {start}")


def build_probe(build_dir: Path, repo: Path, target: str) -> Path:
    cm_path = repo / "libs" / "qsynedit" / "CMakeLists.txt"
    orig = cm_path.read_bytes()
    bench_src = (Path(__file__).resolve().parent / "auto_indent_lineflags_bench.cpp").as_posix()
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORM", None)
    try:
        with cm_path.open("a", encoding="utf-8", newline="\n") as f:
            f.write(f"\nadd_executable({target} {bench_src})\n")
            f.write(f"target_link_libraries({target} PRIVATE qsynedit Qt::Core Qt::Gui Qt::Widgets Qt::Test)\n")
        subprocess.run(["cmake", "-S", str(repo), "-B", str(build_dir)],
                       cwd=str(repo), env=env, check=True, stdout=subprocess.DEVNULL)
        subprocess.run(["cmake", "--build", str(build_dir), "--target", target, "--parallel", "8"],
                       cwd=str(repo), env=env, check=True)
    finally:
        cm_path.write_bytes(orig)
        subprocess.run(["cmake", "-S", str(repo), "-B", str(build_dir)],
                       cwd=str(repo), env=env, check=True, stdout=subprocess.DEVNULL)

    exe = build_dir / "libs" / "qsynedit" / (target + (".exe" if os.name == "nt" else ""))
    if not exe.is_file():
        raise RuntimeError(f"Probe executable not found after build: {exe}")
    return exe


def run_once(exe: Path, root: Path, timeout_s: int = 300) -> str:
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORM", None)
    return subprocess.check_output([str(exe), "bench", str(root)], cwd=str(exe.parent),
                                   env=env, timeout=timeout_s).decode("utf-8", errors="replace")


def parse_sample(lines, res, tag):
    for l in lines:
        parts = dict(t.split("=", 1) for t in l.split() if "=" in t)
        if l.startswith("AI_AVG_WEIGHTED"):
            key = f"AI_WEIGHTED_{parts['file']}_warm{parts['warm']}"
            res[tag].setdefault(key + "_pair_us", []).append(float(parts["pair_us"]))
            res[tag].setdefault(key + "_calc_us", []).append(float(parts["calc_us"]))
        elif l.startswith("AI_AVG ") and parts.get("warm") == "1":
            key = f"AI_GROUP_{parts['file']}_{parts['group']}_pair_us"
            res[tag].setdefault(key, []).append(float(parts["medPair_us"]))
        elif l.startswith("REPARSE_ALL ") and parts["file"] == "miniaudio":
            res[tag].setdefault("REPARSE_ALL_miniaudio_ms", []).append(float(parts["median_us"]) / 1000.0)
        elif l.startswith("PASTE_SCALE") and parts.get("ai") == "1":
            res[tag].setdefault(f"PASTE_{l.split()[1]}_ms", []).append(float(parts["medTotal_us"]) / 1000.0)
        elif l.startswith("PUT_BENCH "):
            name = l.split()[1].split("=", 1)[1]
            res[tag].setdefault(f"PUTLINE_{name}_us", []).append(float(parts["med_us"]))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", required=True, help="Candidate configured CMake build dir (Release for timing)")
    parser.add_argument("--repo-root", default=None, help="Candidate repo root (auto-detected by default)")
    parser.add_argument("--baseline-build-dir", default=None, help="Optional baseline configured CMake build dir")
    parser.add_argument("--baseline-repo-root", default=None, help="Baseline source root (required with baseline build dir)")
    parser.add_argument("--root", default=None,
                        help="Directory providing miniaudio.h and cpp.cpp inputs (default: candidate repo root, shared by both sides)")
    parser.add_argument("--rounds", type=int, default=3, help="Alternating rounds (default: 3)")
    args = parser.parse_args()

    script_dir = Path(__file__).resolve().parent
    repo = Path(args.repo_root).resolve() if args.repo_root else find_repo_root(script_dir)
    build_dir = Path(args.build_dir).resolve()

    if args.baseline_build_dir:
        if not args.baseline_repo_root:
            raise SystemExit("--baseline-repo-root is required with --baseline-build-dir")
        base_repo = Path(args.baseline_repo_root).resolve()
        base_bdir = Path(args.baseline_build_dir).resolve()
        base_exe = build_probe(base_bdir, base_repo, "auto_indent_lineflags_bench_base")
    else:
        base_exe = None

    cand_exe = build_probe(build_dir, repo, "auto_indent_lineflags_bench")
    root = Path(args.root).resolve() if args.root else repo

    res = {"BASE": {}, "CAND": {}}
    for r in range(max(1, args.rounds)):
        if base_exe is not None:
            out_b = run_once(base_exe, root)
            parse_sample(out_b.splitlines(), res, "BASE")
            out_c = run_once(cand_exe, root)
            parse_sample(out_c.splitlines(), res, "CAND")
        else:
            out_c = run_once(cand_exe, root)
            parse_sample(out_c.splitlines(), res, "CAND")
        print(f"completed round {r + 1}", flush=True)

    for k in sorted(res["CAND"]):
        c = statistics.median(res["CAND"][k])
        if base_exe is not None and k in res["BASE"]:
            b = statistics.median(res["BASE"][k])
            print(f"{k:40s} BASE={b:12.3f}  CAND={c:12.3f}  ratio={c / b if b else 0:.3f}")
        else:
            print(f"{k:40s} MEDIAN={c:12.3f}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
