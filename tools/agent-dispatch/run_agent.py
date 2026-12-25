#!/usr/bin/env python3
"""Dispatch fresh, context-isolated Kimi Code sub-agent runs via `kimi -p`.

Each run starts a new `kimi` process with no prior conversation state, binds the
project agent profile (`.kimi-code/agents/<role>.md`) and its required model:
  designer   -> kimi-code/k3.1-pro (writes docs only)
  reviewer   -> kimi-code/k3.1-pro (read-only reviewer)
  reviewer-k3 -> kimi-code/k3 (read-only cross-check reviewer)

Subcommands:
  run           Run one role with a compressed brief file.
  dual-review   Run `reviewer` and `reviewer-k3` concurrently on the same brief.
"""

import argparse
import concurrent.futures
import pathlib
import subprocess
import sys
import tempfile
import time

ROLE_MODELS = {
    "designer": "kimi-code/k3.1-pro",
    "reviewer": "kimi-code/k3.1-pro",
    "reviewer-k3": "kimi-code/k3",
}

DEFAULT_OUT_DIR = pathlib.Path(tempfile.gettempdir()) / "redpanda-subagent-logs"


def run_role(role, brief_path, prompt_extra, out_dir, label, kimi_bin):
    model = ROLE_MODELS[role]
    brief_abs = str(pathlib.Path(brief_path).resolve())
    prompt = (
        f"先完整读取压缩简报文件 {brief_abs} ，严格按简报范围、硬约束与要求独立工作。"
        "只以磁盘上的实际代码、测试与设计文档为依据。"
    )
    if prompt_extra:
        prompt += prompt_extra.strip()
    prompt += " 最终消息输出完整、自包含的报告（审核者须给出 Blocker/Major/Minor 与文件:行号证据及最终结论）。"

    out_dir.mkdir(parents=True, exist_ok=True)
    stdout_path = out_dir / f"{label}-{role}.stdout.log"
    stderr_path = out_dir / f"{label}-{role}.stderr.log"

    start = time.time()
    with open(stdout_path, "wb") as fout, open(stderr_path, "wb") as ferr:
        proc = subprocess.run(
            [kimi_bin, "--agent", role, "-m", model, "-p", prompt],
            cwd=str(pathlib.Path.cwd()),
            stdout=fout,
            stderr=ferr,
            check=False,
        )
    elapsed = time.time() - start
    text = stdout_path.read_text(encoding="utf-8", errors="replace")
    return role, proc.returncode, elapsed, stdout_path, stderr_path, text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kimi-bin", default="kimi")
    parser.add_argument("--out-dir", type=pathlib.Path, default=DEFAULT_OUT_DIR)
    sub = parser.add_subparsers(dest="command", required=True)

    p_run = sub.add_parser("run", help="Run a single fresh sub-agent role")
    p_run.add_argument("--role", required=True, choices=sorted(ROLE_MODELS))
    p_run.add_argument("--brief", required=True)
    p_run.add_argument("--prompt", default="")
    p_run.add_argument("--label", default=None)

    p_dual = sub.add_parser("dual-review", help="Run reviewer and reviewer-k3 in parallel on one brief")
    p_dual.add_argument("--brief", required=True)
    p_dual.add_argument("--prompt", default="")
    p_dual.add_argument("--label", required=True)

    args = parser.parse_args()

    if args.command == "run":
        label = args.label or f"{time.strftime('%Y%m%d-%H%M%S')}-{args.role}"
        role, code, elapsed, out_p, err_p, text = run_role(
            args.role, args.brief, args.prompt, args.out_dir, label, args.kimi_bin
        )
        print(f"[{role}] exit={code} elapsed={elapsed:.1f}s log={out_p} err={err_p}", file=sys.stderr)
        print(text)
        return code

    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        futures = [
            pool.submit(run_role, role, args.brief, args.prompt, args.out_dir, args.label, args.kimi_bin)
            for role in ("reviewer", "reviewer-k3")
        ]
        results = [f.result() for f in futures]

    status = 0
    for role, code, elapsed, out_p, err_p, text in results:
        print(f"\n================ {role} (exit={code}, {elapsed:.1f}s, log={out_p}, err={err_p}) ================\n")
        print(text)
        if code != 0:
            status = code if status == 0 else status
    return status


if __name__ == "__main__":
    sys.exit(main())
