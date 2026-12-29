#!/usr/bin/env python3
"""trap_coverage.py - survey which classic Mac Toolbox traps are exercised
by running applications.

This tool helps identify gaps in trap coverage by running classic Mac
CODE-resource applications through test_real and recording which traps
they call. Apps that fault, time out, or return unimpErr reveal missing
trap implementations that need to be added.

Usage:
  python3 trap_coverage.py <root-dir> <test-real-binary> [--max-apps N]
  [--timeout SECONDS] [--report REPORT.md]
"""

import argparse
import os
import struct
import subprocess
import sys

try:
    import progressbar
except ImportError:
    progressbar = None


def find_code_apps(root):
    """Walk root recursively, returning paths that appear to be classic
    Mac CODE-resource applications."""
    found = []
    for dirpath, dirnames, filenames in os.walk(root):
        for fn in filenames:
            p = os.path.join(dirpath, fn)
            rp = p + '/..namedfork/rsrc'
            try:
                d = open(rp, 'rb').read()
            except OSError:
                continue
            if len(d) < 0x100:
                continue
            dataoff, mapoff, data_len, map_len = struct.unpack('>IIII', d[:16])
            if mapoff >= len(d) or mapoff + map_len > len(d):
                continue
            m = d[mapoff:mapoff + map_len]
            tl = struct.unpack('>H', m[24:26])[0]
            if tl + 2 > map_len:
                continue
            nt = struct.unpack('>H', m[tl:tl + 2])[0] + 1
            for i in range(nt):
                t = m[tl + 2 + i * 8:tl + 10 + i * 8]
                if t[:4] == b'CODE':
                    found.append(p)
                    break
    return found


def run_app(test_real, app_path, timeout=10):
    """Run test_real on app_path and return the trap names seen."""
    try:
        proc = subprocess.run(
            [test_real, app_path],
            capture_output=True, text=True, timeout=timeout,
            env={**os.environ, 'CLASSIC68K_TRACE': 'traps'}
        )
    except subprocess.TimeoutExpired:
        return None, 'timeout'
    except Exception as e:
        return None, f'error: {e}'

    output = proc.stderr + proc.stdout
    traps = []
    for line in output.splitlines():
        if line.startswith('[TRAP] '):
            parts = line.split()
            if len(parts) >= 2:
                traps.append(parts[1])
    return traps, None


def main():
    parser = argparse.ArgumentParser(description='Survey trap coverage for classic apps')
    parser.add_argument('root', help='directory to scan for CODE apps')
    parser.add_argument('test_real', help='path to test_real binary')
    parser.add_argument('--max-apps', type=int, default=30,
                        help='maximum apps to test')
    parser.add_argument('--start-index', type=int, default=0,
                        help='starting app index')
    parser.add_argument('--timeout', type=int, default=10,
                        help='per-app timeout in seconds')
    parser.add_argument('--report', default='trap_coverage_report.md',
                        help='output report file')
    args = parser.parse_args()

    apps = find_code_apps(args.root)
    print(f'Found {len(apps)} CODE-resource apps under {args.root}')

    batch_apps = apps[args.start_index : args.start_index + args.max_apps]
    print(f'Testing batch of {len(batch_apps)} apps (index {args.start_index} to {args.start_index + len(batch_apps)})')

    trap_counts = {}
    app_results = []
    bar = None
    if progressbar:
        bar = progressbar.ProgressBar(max_value=len(batch_apps))

    for i, app in enumerate(batch_apps):
        if bar:
            bar.update(i)
        traps, err = run_app(args.test_real, app, args.timeout)
        if err == 'timeout':
            app_results.append((app, 'timeout', []))
            continue
        if err:
            app_results.append((app, f'error: {err}', []))
            continue
        if traps:
            for t in traps:
                trap_counts[t] = trap_counts.get(t, 0) + 1
        app_results.append((app, 'ok', traps))

    if bar:
        bar.finish()

    # Generate report
    lines = []
    lines.append('# Trap Coverage Survey Report')
    lines.append(f'\\nApps tested: {len(app_results)}')
    lines.append(f'Unique traps encountered: {len(trap_counts)}')
    lines.append('\\n## Trap Frequency (most common first)')
    lines.append('\\n| Trap | Count |')
    lines.append('|------|-------|')
    for trap, count in sorted(trap_counts.items(), key=lambda x: -x[1]):
        lines.append(f'| {trap} | {count} |')
    lines.append('\\n## Per-App Results')
    lines.append('\\n| App | Status | Traps |')
    lines.append('|-----|--------|-------|')
    for app, status, traps in app_results:
        trap_str = ', '.join(traps) if traps else '(none)'
        lines.append(f'| {app} | {status} | {trap_str} |')

    report = '\\n'.join(lines)
    with open(args.report, 'w') as f:
        f.write(report)
    print(f'\\nReport written to {args.report}')
    print(f'\\nMost common traps:')
    for trap, count in sorted(trap_counts.items(), key=lambda x: -x[1])[:15]:
        print(f'  {trap}: {count}')


if __name__ == '__main__':
    main()
