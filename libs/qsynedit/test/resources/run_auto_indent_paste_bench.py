"""Build and run the multi-line auto-indent paste scaling probe against an existing build tree.

Temporarily registers auto_indent_paste_bench.cpp in libs/qsynedit/CMakeLists.txt to link the
in-tree qsynedit target, builds it in the given build directory, restores CMakeLists.txt and
reconfigures in a finally block so the temporary target never stays in build files.
"""

import argparse
import os
from pathlib import Path
import subprocess


def find_repo_root(start: Path) -> Path:
    for candidate in [start, *start.parents]:
        cm = candidate / "CMakeLists.txt"
        if cm.is_file() and "RedPanda" in cm.read_text(encoding="utf-8", errors="ignore"):
            return candidate
    raise RuntimeError(f"Cannot locate RedPanda repo root from {start}")


def main() -> int:
    script_dir = Path(__file__).resolve().parent
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", required=True,
                        help="Existing configured CMake build directory (Release for timing)")
    parser.add_argument("--repo-root", default=None, help="Repo root (auto-detected by default)")
    parser.add_argument("--runs", type=int, default=2, help="Number of probe runs (default: 2)")
    args = parser.parse_args()

    repo = Path(args.repo_root).resolve() if args.repo_root else find_repo_root(script_dir)
    build_dir = Path(args.build_dir).resolve()
    if not (build_dir / "CMakeCache.txt").is_file():
        raise SystemExit(f"Not a configured CMake build directory: {build_dir}")

    cm_path = repo / "libs" / "qsynedit" / "CMakeLists.txt"
    orig = cm_path.read_bytes()
    bench_src = (script_dir / "auto_indent_paste_bench.cpp").as_posix()
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORM", None)

    exe = build_dir / "libs" / "qsynedit" / "auto_indent_paste_bench.exe"
    if os.name != "nt":
        exe = build_dir / "libs" / "qsynedit" / "auto_indent_paste_bench"

    try:
        with cm_path.open("a", encoding="utf-8", newline="\n") as f:
            f.write(f"\nadd_executable(auto_indent_paste_bench {bench_src})\n")
            f.write("target_link_libraries(auto_indent_paste_bench PRIVATE qsynedit Qt::Core Qt::Gui Qt::Widgets)\n")
        subprocess.run(["cmake", "-S", str(repo), "-B", str(build_dir)],
                       cwd=str(repo), env=env, check=True, stdout=subprocess.DEVNULL)
        subprocess.run(["cmake", "--build", str(build_dir), "--target", "auto_indent_paste_bench",
                        "--parallel", "8"], cwd=str(repo), env=env, check=True)
        for i in range(args.runs):
            out = subprocess.check_output([str(exe)], cwd=str(build_dir / "libs" / "qsynedit"),
                                          env=env).decode("utf-8", errors="replace")
            print(f"=== auto_indent_paste run {i + 1} ===")
            print(out, end="")
    finally:
        cm_path.write_bytes(orig)
        subprocess.run(["cmake", "-S", str(repo), "-B", str(build_dir)],
                       cwd=str(repo), env=env, check=True, stdout=subprocess.DEVNULL)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
