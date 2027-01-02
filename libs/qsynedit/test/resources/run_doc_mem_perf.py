#!/usr/bin/env python3
"""Build and compare Document memory / performance probe across git refs.

Manual profiling tool only; never registered into CTest.
Uses miniaudio.h by default (shared input read from --input).
"""

import argparse
import os
import re
import statistics
import subprocess
import sys
from pathlib import Path

PERF_KEYS = [
    'setContentsMs', 'reparseMs', 'put1kNoParseMs', 'put400ParseMs',
    'brace40EditsMs', 'insDel4kMs', 'bulkDef20kMs', 'wrap20kMs', 'seqQueryNs',
    'glyphFetchOnlyMs', 'glyphAllMs',
]
MEM_KEYS = ['loadPrivDelta', 'loadWsDelta', 'parsePrivDelta', 'wrapAllPrivDelta', 'wrapAllWsDelta']
WRAP_READ_KEY = 'wrapGlyphXReadMs'


def find_repo_root() -> Path:
    for p in Path(__file__).resolve().parents:
        if (p / 'libs/qsynedit/CMakeLists.txt').exists():
            return p
    raise SystemExit('cannot locate repo root containing libs/qsynedit/CMakeLists.txt')


def read_cache_info(build_dir: Path):
    cache = (build_dir / 'CMakeCache.txt').read_text(encoding='utf-8', errors='replace')
    info = {}
    for key in ('Qt5_DIR', 'Qt6_DIR', 'CMAKE_CXX_COMPILER', 'CMAKE_MAKE_PROGRAM', 'CMAKE_GENERATOR', 'SDCC'):
        m = re.search(rf'^{key}:[^=]+=(.+)$', cache, re.M)
        if m:
            info[key] = m.group(1).strip()
    return info


def seq_lookup_mode(src_dir: Path) -> int:
    text = (src_dir / 'libs/qsynedit/qsynedit/document.h').read_text(encoding='utf-8')
    if 'isLineSeqExistsNoLock(' in text:
        return 2
    if 'bool isLineSeqExists(' in text:
        return 1
    return 0


def build_probe(tag, src_dir, bdir, target, cache_info, env):
    cm = Path(src_dir) / 'libs/qsynedit/CMakeLists.txt'
    orig = cm.read_bytes()
    log_path = bdir.parent / f'build_{tag}.log'
    try:
        with cm.open('a', encoding='utf-8', newline='\n') as f:
            f.write(f'\nadd_executable({target} {Path(__file__).resolve().parent.as_posix()}/doc_mem_perf_probe.cpp)\n')
            f.write(f'target_link_libraries({target} PRIVATE qsynedit Qt::Core Qt::Gui Qt::Widgets psapi)\n')
            f.write(f'target_compile_definitions({target} PRIVATE SEQ_LOOKUP_MODE={seq_lookup_mode(Path(src_dir))})\n')

        bdir.mkdir(parents=True, exist_ok=True)
        with log_path.open('wb') as lf:
            conf = ['cmake', '-S', str(src_dir), '-B', str(bdir),
                    '-DCMAKE_BUILD_TYPE=Release',
                    '-DLUA_ADDON=OFF', '-DVCS=OFF',
                    '-DQSYNEDIT_BUILD_MULTIVIEW_DEMO=OFF',
                    '-DQSYNEDIT_BUILD_PROFILE_TESTS=OFF']
            gen = cache_info.get('CMAKE_GENERATOR')
            if gen:
                conf += ['-G', gen]
            if 'Qt5_DIR' in cache_info:
                qt_dir = Path(cache_info['Qt5_DIR'])
                conf.append(f'-DQt5_DIR={cache_info["Qt5_DIR"]}')
                conf.append(f'-DCMAKE_PREFIX_PATH={qt_dir.parent.parent.parent.as_posix()}')
            if 'Qt6_DIR' in cache_info:
                qt_dir = Path(cache_info['Qt6_DIR'])
                conf.append(f'-DQt6_DIR={cache_info["Qt6_DIR"]}')
                conf.append(f'-DCMAKE_PREFIX_PATH={qt_dir.parent.parent.parent.as_posix()}')
            if 'SDCC' in cache_info:
                conf.append(f'-DSDCC={cache_info["SDCC"]}')
            if 'CMAKE_CXX_COMPILER' in cache_info:
                conf.append(f'-DCMAKE_CXX_COMPILER={cache_info["CMAKE_CXX_COMPILER"]}')
            if 'CMAKE_MAKE_PROGRAM' in cache_info:
                conf.append(f'-DCMAKE_MAKE_PROGRAM={cache_info["CMAKE_MAKE_PROGRAM"]}')
            subprocess.run(conf, env=env, stdout=lf, stderr=subprocess.STDOUT, check=True)
            subprocess.run(['cmake', '--build', str(bdir), '--target', target, '--parallel', '8'],
                           env=env, stdout=lf, stderr=subprocess.STDOUT, check=True)
    except subprocess.CalledProcessError:
        print(f'build failed for {tag}, see {log_path}', file=sys.stderr)
        raise
    finally:
        cm.write_bytes(orig)

    exe = bdir / 'libs/qsynedit' / (target + '.exe')
    if not exe.exists():
        raise SystemExit(f'probe executable not found: {exe} (see {log_path})')
    return exe


def main():
    repo = find_repo_root()
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--refs', nargs='+', default=['master', 'HEAD'],
                    help='git refs to compare (each built in its own temporary detached worktree)')
    ap.add_argument('--work-dir', required=True,
                    help='directory for temporary worktrees and Release build dirs (use R: on this machine)')
    ap.add_argument('--cache-from', default=str(repo),
                    help='existing Release build dir or repo build dir with CMakeCache.txt to copy Qt/compiler settings from')
    ap.add_argument('--input', default=str(repo / 'libs/qsynedit/test/resources/miniaudio.h'),
                    help='input text file shared by all builds')
    ap.add_argument('--rounds', type=int, default=5)
    ap.add_argument('--keep-temp', action='store_true')
    args = ap.parse_args()

    cache_dir = Path(args.cache_from)
    if cache_dir.is_file():
        cache_dir = cache_dir.parent
    cache_info = read_cache_info(cache_dir) if (cache_dir / 'CMakeCache.txt').exists() else {}

    env = os.environ.copy()
    work = Path(args.work_dir)
    work.mkdir(parents=True, exist_ok=True)
    tags = [f'r{i}' for i in range(len(args.refs))]
    exes = {}
    wts = []

    try:
        for tag, ref in zip(tags, args.refs):
            wt = work / f'wt-{tag}'
            bdir = work / f'build-{tag}'
            subprocess.run(['git', '-C', str(repo), 'worktree', 'add', '--detach', str(wt), ref],
                           check=True, env=env)
            wts.append(wt)
            exes[tag] = build_probe(tag, wt, bdir, f'doc_mem_perf_{tag}', cache_info, env)
            print(f'built {tag} ({ref}): {exes[tag]}', flush=True)

        mem_vals = {t: {k: [] for k in MEM_KEYS + [WRAP_READ_KEY]} for t in tags}
        for _ in range(args.rounds):
            for t in tags:
                out = subprocess.check_output([str(exes[t]), 'mem', args.input], env=env).decode()
                line = [l for l in out.splitlines() if l.startswith('MEM_RESULT')][-1]
                parts = dict(p.split('=') for p in line.split()[1:])
                for k in MEM_KEYS + [WRAP_READ_KEY]:
                    mem_vals[t][k].append(float(parts[k]))

        perf_vals = {t: {k: [] for k in PERF_KEYS} for t in tags}
        for r in range(args.rounds):
            for t in tags:
                out = subprocess.check_output([str(exes[t]), 'perf', args.input], env=env).decode()
                line = [l for l in out.splitlines() if l.startswith('PERF_RESULT')][-1]
                parts = dict(p.split('=') for p in line.split()[1:])
                for k in PERF_KEYS:
                    perf_vals[t][k].append(float(parts[k]))
            print(f'perf round {r + 1}/{args.rounds} done', flush=True)

        print('\n=== MEMORY (median PrivateBytes / WorkingSet delta MB) ===')
        for k in MEM_KEYS:
            vals = {t: statistics.median(mem_vals[t][k]) for t in tags}
            print(f'{k:18s} ' + '  '.join(f'{tag}({ref})={vals[tag]:.2f}' for tag, ref in zip(tags, args.refs)))
        vals = {t: statistics.median(mem_vals[t][WRAP_READ_KEY]) for t in tags}
        print(f'{WRAP_READ_KEY:18s} ' + '  '.join(f'{tag}({ref})={vals[tag]:.2f}' for tag, ref in zip(tags, args.refs)))

        print('\n=== PERFORMANCE (median ms, seqQueryNs in ns) ===')
        for k in PERF_KEYS:
            vals = {t: statistics.median(perf_vals[t][k]) for t in tags}
            print(f'{k:16s} ' + '  '.join(f'{tag}({ref})={vals[tag]:.2f}' for tag, ref in zip(tags, args.refs)))
    finally:
        if not args.keep_temp:
            for wt in wts:
                subprocess.run(['git', '-C', str(repo), 'worktree', 'remove', '--force', str(wt)],
                               env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            subprocess.run(['git', '-C', str(repo), 'worktree', 'prune'], env=env,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


if __name__ == '__main__':
    main()
