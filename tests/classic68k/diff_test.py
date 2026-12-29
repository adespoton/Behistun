#!/usr/bin/env python3
"""
Differential testing harness for classic 68k applications.

Runs the same CODE-resource application in both Behistun and Systemless,
comparing trap sequences, window/menu creation, and quit behavior to
identify divergences in trap implementation.

Usage:
    python3 diff_test.py <path-to-app> [--behistun <path>] [--systemless <path>]
    python3 diff_test.py --list-apps
    python3 diff_test.py --all-behistun-apps
"""

import argparse
import json
import os
import re
import struct
import subprocess
import sys
from pathlib import Path


BEHISTUN_TEST_REAL = Path(__file__).resolve().parent / "build" / "test_real"
SYSTEMLESS_BINARY = Path("/tmp/systemless-ref/target/debug/systemless")
SYSTEMLESS_BUILD_LOG = Path("/tmp/systemless_build.log")
TRAPS_TSV = Path(__file__).resolve().parent.parent / "src" / "classic68k" / "traps.tsv"


# ---------------------------------------------------------------------------
# Trap name/word lookup from traps.tsv
# ---------------------------------------------------------------------------

def load_trap_registry(tsv_path: Path) -> dict[str, int]:
    """Load trap name -> word mapping from traps.tsv."""
    registry = {}
    if not tsv_path.exists():
        return registry
    with open(tsv_path) as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            parts = line.strip().split("\t")
            if len(parts) >= 2:
                try:
                    word = int(parts[0], 16)
                    name = parts[1]
                    registry[name] = word
                except ValueError:
                    continue
    return registry


TRAP_REGISTRY = load_trap_registry(TRAPS_TSV)


def trap_word(name: str) -> str | None:
    """Look up trap word (hex) from trap name."""
    word = TRAP_REGISTRY.get(name)
    if word is not None:
        return f"0x{word:04X}"
    return None


# ---------------------------------------------------------------------------
# App discovery: find CODE-resource apps under /Users/Shared/Documents
# ---------------------------------------------------------------------------

def find_code_apps(root: str = "/Users/Shared/Documents", max_apps: int | None = None) -> list[str]:
    """Walk root looking for files with a CODE resource fork."""
    apps = []
    for dirpath, _, filenames in os.walk(root):
        for fn in filenames:
            p = os.path.join(dirpath, fn)
            rp = p + "/..namedfork/rsrc"
            try:
                d = open(rp, "rb").read()
            except OSError:
                continue
            if len(d) < 0x100:
                continue
            try:
                dataoff, mapoff, data_len, map_len = struct.unpack(">IIII", d[:16])
                m = d[mapoff:mapoff + map_len]
                tl = struct.unpack(">H", m[24:26])[0]
                nt = struct.unpack(">H", m[tl:tl + 2])[0] + 1
                has_code = False
                for i in range(nt):
                    t = m[tl + 2 + i * 8:tl + 10 + i * 8]
                    if t[:4] == b"CODE":
                        has_code = True
                        break
                if has_code:
                    apps.append(p)
                    if max_apps and len(apps) >= max_apps:
                        return apps
            except Exception:
                continue
    return apps


# ---------------------------------------------------------------------------
# Behistun runner
# ---------------------------------------------------------------------------

def run_behistun(app_path: str, timeout: int = 10, trace: bool = True) -> dict:
    """Run Behistun's test_real on an app, capturing trap trace and exit info."""
    env = dict(os.environ)
    if trace:
        env["CLASSIC68K_TRACE"] = "traps"

    result = subprocess.run(
        [str(BEHISTUN_TEST_REAL), app_path],
        capture_output=True, text=True, timeout=timeout, env=env,
    )

    traps = []
    faults = []
    windows_created = []
    menus_created = []
    quit_requested = False
    exit_to_shell = False

    for line in (result.stderr + result.stdout).splitlines():
        m = re.match(r"\[TRAP\] (\w+) pc=\$([0-9a-fA-F]+)", line)
        if m:
            traps.append({"trap": m.group(1), "pc": m.group(2),
                          "word": trap_word(m.group(1))})
        if "not served" in line:
            m2 = re.search(r"0x([0-9a-fA-F]+)", line)
            if m2:
                faults.append({"trap_word": m2.group(1), "line": line.strip()})
        if "instruction timeout" in line:
            faults.append({"type": "instruction_timeout", "line": line.strip()})
        if "Command-Q" in line:
            quit_requested = True
        if "ExitToShell" in line:
            exit_to_shell = True
        if "window_create" in line.lower() or "newwindow" in line.lower():
            windows_created.append(line.strip())
        if "menu_create" in line.lower() or "newmenu" in line.lower():
            menus_created.append(line.strip())

    return {
        "app": app_path,
        "engine": "behistun",
        "traps": traps,
        "faults": faults,
        "windows_created": windows_created,
        "menus_created": menus_created,
        "quit_requested": quit_requested,
        "exit_to_shell": exit_to_shell,
        "returncode": result.returncode,
        "stderr_tail": "\n".join(result.stderr.splitlines()[-5:]) if result.stderr else "",
    }


# ---------------------------------------------------------------------------
# Systemless runner
# ---------------------------------------------------------------------------

def systemless_available() -> bool:
    """Check if Systemless binary exists and is executable."""
    if SYSTEMLESS_BINARY.exists() and os.access(SYSTEMLESS_BINARY, os.X_OK):
        return True
    if SYSTEMLESS_BUILD_LOG.exists():
        return False
    return False


def run_systemless(app_path: str, timeout: int = 10) -> dict | None:
    """Run Systemless against an app, capturing trap trace and exit info."""
    if not systemless_available():
        return None

    # Systemless is a GUI app that doesn't exit on its own. Use subprocess.run
    # with timeout - it kills the process on timeout but returns captured output.
    try:
        result = subprocess.run(
            [str(SYSTEMLESS_BINARY), app_path],
            capture_output=True, text=True, timeout=timeout,
        )
    except subprocess.TimeoutExpired as e:
        # Process was killed by timeout; capture whatever output we got
        result = e
        # e.stdout and e.stderr may contain partial output

    traps = []
    faults = []
    windows_created = []
    menus_created = []

    output = ""
    if result.stdout:
        output += result.stdout if isinstance(result.stdout, str) else result.stdout.decode("utf-8", errors="replace")
    if result.stderr:
        output += result.stderr if isinstance(result.stderr, str) else result.stderr.decode("utf-8", errors="replace")
    for line in output.splitlines():
        # Systemless trap logging format: [TRAP] PBOpen("file", perm=0)
        # or: [TRAP] GetNewDialog(257)
        m = re.match(r"\[TRAP\] ([A-Za-z0-9]+)", line)
        if m:
            trap_name = m.group(1)
            traps.append({"trap": trap_name, "pc": None,
                          "word": trap_word(trap_name)})
        if "fault" in line.lower() or "panic" in line.lower():
            faults.append({"line": line.strip()})
        if "window" in line.lower() and ("create" in line.lower() or "new" in line.lower()):
            windows_created.append(line.strip())
        if "menu" in line.lower() and ("create" in line.lower() or "new" in line.lower()):
            menus_created.append(line.strip())

    return {
        "app": app_path,
        "engine": "systemless",
        "traps": traps,
        "faults": faults,
        "windows_created": windows_created,
        "menus_created": menus_created,
        "returncode": result.returncode if hasattr(result, 'returncode') else -1,
        "stderr_tail": "",
    }


# ---------------------------------------------------------------------------
# Comparison
# ---------------------------------------------------------------------------

def compare_runs(behistun: dict, systemless: dict | None) -> dict:
    """Compare Behistun and Systemless runs, returning a diff report."""
    b_traps = [t["trap"] for t in behistun["traps"]]
    b_words = [t["word"] for t in behistun["traps"]]
    s_traps = [t["trap"] for t in systemless["traps"]] if systemless else []
    s_words = [t["word"] for t in systemless["traps"]] if systemless else []

    # Find first divergence
    first_divergence = None
    for i in range(min(len(b_traps), len(s_traps))):
        if b_traps[i] != s_traps[i]:
            first_divergence = {
                "index": i,
                "behistun": b_traps[i],
                "behistun_word": b_words[i] if i < len(b_words) else None,
                "systemless": s_traps[i],
                "systemless_word": s_words[i] if i < len(s_words) else None,
            }
            break

    # Traps in Behistun but not Systemless
    b_only = [t for t in b_traps if t not in s_traps]
    s_only = [t for t in s_traps if t not in b_traps] if systemless else []

    return {
        "app": behistun["app"],
        "behistun_traps": len(b_traps),
        "systemless_traps": len(s_traps) if systemless else 0,
        "first_divergence": first_divergence,
        "behistun_only_traps": b_only[:20],  # cap at 20
        "systemless_only_traps": s_only[:20],
        "behistun_faults": behistun["faults"],
        "systemless_faults": systemless["faults"] if systemless else [],
        "behistun_windows": behistun["windows_created"],
        "systemless_windows": systemless["windows_created"] if systemless else [],
        "behistun_menus": behistun["menus_created"],
        "systemless_menus": systemless["menus_created"] if systemless else [],
        "behistun_quit": behistun["quit_requested"],
        "behistun_exit_to_shell": behistun["exit_to_shell"],
        "match": first_divergence is None and len(b_only) == 0 and len(s_only) == 0,
    }


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def main():
    parser = argparse.ArgumentParser(
        description="Differential testing: Behistun vs Systemless classic Mac apps"
    )
    parser.add_argument("app", nargs="?", help="Path to classic Mac app")
    parser.add_argument("--behistun", default=str(BEHISTUN_TEST_REAL),
                        help="Path to Behistun test_real binary")
    parser.add_argument("--systemless", default=str(SYSTEMLESS_BINARY),
                        help="Path to Systemless binary")
    parser.add_argument("--timeout", type=int, default=10,
                        help="Timeout in seconds per app run")
    parser.add_argument("--list-apps", action="store_true",
                        help="List all CODE-resource apps found under /Users/Shared/Documents")
    parser.add_argument("--all-behistun-apps", action="store_true",
                        help="Run differential test on all CODE-resource apps")
    parser.add_argument("--max-apps", type=int, default=50,
                        help="Maximum apps for --all-behistun-apps")
    parser.add_argument("--json", action="store_true",
                        help="Output results as JSON")
    args = parser.parse_args()

    if args.list_apps:
        apps = find_code_apps()
        print(f"Found {len(apps)} CODE-resource apps under /Users/Shared/Documents")
        for p in apps:
            print(f"  {p}")
        return

    if args.all_behistun_apps:
        apps = find_code_apps(max_apps=args.max_apps)
        print(f"Running differential test on {len(apps)} apps...")
        results = []
        for app in apps:
            b = run_behistun(app, timeout=args.timeout)
            s = run_systemless(app, timeout=args.timeout) if systemless_available() else None
            r = compare_runs(b, s)
            results.append(r)
            status = "MATCH" if r["match"] else "DIFFER"
            print(f"  {status}: {os.path.basename(app)} "
                  f"(BH:{r['behistun_traps']} traps, SL:{r['systemless_traps']} traps)")
        # Summary
        matched = sum(1 for r in results if r["match"])
        print(f"\n{matched}/{len(results)} apps matched")
        return

    if not args.app:
        parser.print_help()
        return

    app = args.app
    print(f"Running differential test on: {app}")
    print()

    b = run_behistun(app, timeout=args.timeout)
    print(f"Behistun: {len(b['traps'])} traps, "
          f"quit={b['quit_requested']}, exit_to_shell={b['exit_to_shell']}, "
          f"faults={len(b['faults'])}")
    if b["faults"]:
        for f in b["faults"][:3]:
            print(f"  Fault: {f}")

    s = run_systemless(app, timeout=args.timeout)
    if s:
        print(f"Systemless: {len(s['traps'])} traps, faults={len(s['faults'])}")
        if s["faults"]:
            for f in s["faults"][:3]:
                print(f"  Fault: {f['line'][:80]}")
    else:
        print("Systemless: not available (binary not built yet)")
        s = None

    r = compare_runs(b, s)
    print()
    if r["match"]:
        print("RESULT: TRAPS MATCH")
    else:
        print("RESULT: TRAPS DIFFER")
        if r["first_divergence"]:
            d = r["first_divergence"]
            print(f"  First divergence at trap index {d['index']}:")
            print(f"    Behistun: {d['behistun']} ({d['behistun_word']})")
            print(f"    Systemless: {d['systemless']} ({d['systemless_word']})")
        if r["behistun_only_traps"]:
            print(f"  Behistun-only traps: {r['behistun_only_traps'][:10]}")
        if r["systemless_only_traps"]:
            print(f"  Systemless-only traps: {r['systemless_only_traps'][:10]}")

    if args.json:
        print(json.dumps(r, indent=2))


if __name__ == "__main__":
    main()
