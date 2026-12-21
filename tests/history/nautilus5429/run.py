"""Offline, opt-in comparison of two pinned nautilus-lighter dispatchers (Linux)."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile

from verify import verify

HERE = Path(__file__).resolve().parent
PARENT = "6b845263548f7383bb081c5b146f9ce09aeeedb7"
FIX = "9015d9eb9fc7b2f8b36bc3cb94c5a2fdd05bdb4f"
REVISIONS = {"parent": PARENT, "fixed": FIX}
SOURCE = Path("crates/adapters/lighter/src/execution.rs")
CONTROL = "execution::tests::dispatch_lighter_trade_tracked_synthesizes_accepted_before_filled"
IOC = "execution::tests::terminal_waits_for_all_distinct_fills::case_1_ioc"
WITNESS = "execution::tests::marketreplay_5429"
CARGO = ["cargo", "test", "--locked", "--offline", "-p", "nautilus-lighter", "--lib"]
REPEATS = 3


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def output(directory, *argv):
    return subprocess.check_output(argv, cwd=directory, text=True).strip()


def save(path, value):
    path.write_text(json.dumps(value, indent=2, sort_keys=True) + "\n", encoding="utf8")


def export(repo, sha, tree):
    tree.mkdir()
    # Export tracked files only. No edits to the upstream checkout or its index.
    with subprocess.Popen(["git", "archive", "--format=tar", sha], cwd=repo,
                          stdout=subprocess.PIPE) as git:
        subprocess.run(["tar", "-xf", "-"], stdin=git.stdout, cwd=tree, check=True)
        require(git.wait() == 0, "git archive failed")
    require(output(repo, "git", "rev-parse", sha + "^{commit}") == sha, "wrong revision")


def instrument(tree, out):
    path = tree / SOURCE
    original = path.read_bytes()
    anchor = b"#[cfg(test)]\nmod tests {\n"
    require(original.count(anchor) == 1, "unexpected test module layout")
    witness = path.with_name("marketreplay5429.rs")
    require(not witness.exists(), "test file already present")
    shutil.copyfile(out / "witness.rs", witness)
    addition = b'    include!("marketreplay5429.rs");\n'
    path.write_bytes(original.replace(anchor, anchor + addition))
    require(path.read_bytes().replace(addition, b"") == original, "non-test change")


def test(tree, name, log, env):
    argv = CARGO + [name, "--", "--exact", "--nocapture", "--test-threads=1"]
    with log.open("x", encoding="utf8") as stream:
        print("$", *argv, file=stream, flush=True)
        result = subprocess.run(argv, cwd=tree, env=env, stdout=stream, stderr=subprocess.STDOUT)
    require(result.returncode == 0, f"test failed, see {log}")
    lines = log.read_text(encoding="utf8").splitlines()
    require(any(line.startswith("test result: ok. 1 passed; 0 failed;") for line in lines)
            and any(line.startswith(f"test {name} ...") for line in lines),
            f"expected exactly one test: {log}")
    return [json.loads(line.split("MR5429 ", 1)[1]) for line in lines if "MR5429 " in line]


def run_version(label, sha, repo, out):
    logs = out / label
    logs.mkdir()
    with tempfile.TemporaryDirectory(prefix=f"mr5429-{label}-") as tmp:
        tree = Path(tmp) / "source"
        export(repo, sha, tree)
        # The packages have identical Cargo versions. Never point two exports
        # at the same target directory, even for a native control test.
        env = dict(os.environ, CARGO_TARGET_DIR=str(Path(tmp) / "target"),
                   CARGO_NET_OFFLINE="true", CARGO_INCREMENTAL="0",
                   CARGO_PROFILE_TEST_DEBUG="0")
        info = {
            "commit": sha,
            "rustc": output(tree, "rustc", "-V"),
            "cargo": output(tree, "cargo", "-V"),
            "lock_sha256": digest(tree / "Cargo.lock"),
            "execution_sha256": digest(tree / SOURCE),
        }
        print(label, sha, "native controls", flush=True)
        test(tree, CONTROL, logs / "native.log", env)
        if label == "fixed":
            test(tree, IOC, logs / "ioc.log", env)
        instrument(tree, out)
        info["test_execution_sha256"] = digest(tree / SOURCE)
        for index in range(1, REPEATS + 1):
            print(label, "witness", index, flush=True)
            rows = test(tree, WITNESS, logs / f"run-{index}.log", env)
            save(logs / f"run-{index}.json", rows)
        return info


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repo", type=Path, help="trusted local NautilusTrader clone")
    parser.add_argument("out", type=Path, help="new evidence directory")
    args = parser.parse_args()
    repo, out = args.repo.resolve(), args.out.resolve()
    require(output(repo, "git", "rev-parse", FIX + "^") == PARENT, "not the pinned parent")
    out.mkdir(parents=True)
    for name in ("witness.rs", "expected.json"):
        shutil.copyfile(HERE / name, out / name)
    manifest = {
        "platform": [platform.system(), platform.machine()],
        "flags": CARGO[1:],
        "features": "default",
        "repeats": REPEATS,
        "files": {name: digest(HERE / name) for name in
                  ("witness.rs", "expected.json", "run.py", "verify.py")},
        "versions": {},
    }
    for label, sha in REVISIONS.items():
        manifest["versions"][label] = run_version(label, sha, repo, out)
        save(out / "manifest.json", manifest)
    verify(out)
    save(out / "passed.json", manifest)


if __name__ == "__main__":
    main()
