"""Small offline CI gate. Only two reviewed, synthetic inputs can be shared."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
FIX = HERE.parents[1] / "tests" / "race" / "fixtures"
PINS = {
    "tie": "4a17ab35cda7cbd765959d6cb27aac70a355fb3d26abbbd0b1b3957449f4af6a",
    "noisy": "112d7619ade42286fd3f80c9b8fd07c844998f1486a0ba2fd152f57516599bc3",
}


def export(directory, name, peer, rc):
    # Never upload local result.json, arbitrary repro data, logs or executables.
    # Reconstruct the failure from the original public, synthetic test vector.
    files = {key: (FIX / name / key).read_bytes().replace(b"\r\n", b"\n")
             for key in ("case.json", "events.jsonl", "schedule.jsonl")}
    if hashlib.sha256(b"".join(files.values())).hexdigest() != PINS[name]:
        raise ValueError("unreviewed fixture, artifact withheld")
    directory.mkdir()
    for key, data in files.items():
        (directory / key).write_bytes(data)
    (directory / "failure.json").write_text(json.dumps({
        "fixture": name, "sample": peer, "exit_code": rc,
        "schedules": 16, "attempts": 64, "protocol": "order-peer/1"
    }, indent=2) + "\n")


def main(cli, out):
    out.mkdir(parents=True)
    cases = [("tie", "consumer", None), ("tie", "early", "unaligned_terminal"),
             ("noisy", "retry", "duplicate_fill")]
    for name, sample, reason in cases:
        dest = out / sample
        args = [sys.executable, "-B", HERE / "run.py", "--cli", cli, "--case", FIX / name,
                "--peer", HERE / (sample + ".py"), "--dir", dest]
        try:
            p = subprocess.run(args, capture_output=True, timeout=50)
        except subprocess.TimeoutExpired:
            export(out / "share", name, sample, 3)
            return 1
        try:
            data = json.loads(p.stdout)
            expected = "violation" if reason else "no_violation_in_scope"
            valid = (p.returncode == int(bool(reason)) and data["status"] == "completed"
                     and data["observation"] == expected and data["coverage"]["complete"]
                     and data["stability"] == "repeatable")
            if reason:
                valid = (valid and data["witness"]["issues"][0]["reason"] == reason
                         and data["reduction"] == "one_minimal")
        except (ValueError, KeyError, TypeError, IndexError):
            valid = False
        if not valid:
            export(out / "share", name, sample, p.returncode)
            print("Unexpected result for", name, sample)
            return 1
        print("Verified", name, sample, reason or "no_violation_in_scope")
    return 0


if __name__ == "__main__":
    sys.exit(main(Path(sys.argv[1]).resolve(), Path(sys.argv[2])))
