"""One approved check. No executable, paths or options come from case data."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser()
    for key in ("cli", "peer", "case", "dir"):
        parser.add_argument("--" + key, type=Path, required=True)
    args = parser.parse_args()
    if not args.cli.is_absolute() or not args.peer.is_absolute() or args.dir.exists():
        parser.error("use approved absolute paths and a fresh result directory")
    cmd = [str(args.cli), "race", "check", "--case", str(args.case),
           "--peer", str(args.peer), "--dir", str(args.dir), "--max-schedules", "16",
           "--max-attempts", "64", "--step-ms", "1500", "--timeout-ms", "30000"]
    proc = subprocess.run(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                          stderr=subprocess.DEVNULL, timeout=40)
    if proc.returncode == 2:
        print('{"status":"invalid_input","exit_code":2}')
        return 2
    path = args.dir / "result.json"
    data = path.read_bytes()
    r = json.loads(data)
    if (r["schema"] != "order-check/1" or r["exit_code"] != proc.returncode or
            (proc.returncode == 0 and (r["observation"] != "no_violation_in_scope"
             or r["status"] != "completed" or r["stability"] != "repeatable"
             or not r["coverage"]["complete"]))):
        raise ValueError("inconsistent result")

    # ID strings and free-form metadata stay in local files. Cite arbitrary
    # event IDs via their 1-based schedule position, never as shell tokens.
    rows = [json.loads(line) for line in (args.case / "schedule.jsonl").read_text(
        encoding="utf-8").splitlines() if line.strip()]
    index = {row["event_id"]: i for i, row in enumerate(rows, 1)}
    brief = {key: r[key] for key in ("status", "exit_code", "observation", "stability", "gaps")}
    brief["result_sha256"] = hashlib.sha256(data).hexdigest()
    brief["peer_sha256"] = r["peer_sha256"]
    if "coverage" in r:
        brief["coverage"] = {k: r["coverage"][k] for k in ("complete", "by_result", "schedules")}
    for name in ("baseline", "incomplete_path", "witness", "guarded_control"):
        if name not in r:
            continue
        evidence = r[name]
        order = evidence.get("order") or [c["event_id"] for c in evidence["choices"]]
        brief[name] = {"positions": [index[e] for e in order],
                       "issues": [{k: item[k] for k in ("check", "reason") if k in item}
                                  for item in evidence["violations"] + evidence["gaps"]]}
    if "regression" in r and r["status"] == "completed":
        brief["reduction"] = r["reduction"]["status"]
        brief["regression"] = r["regression"]
    print(json.dumps(brief, sort_keys=True))
    return proc.returncode


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError, TypeError, subprocess.TimeoutExpired):
        print('{"status":"runner_error","exit_code":3}')
        sys.exit(3)
