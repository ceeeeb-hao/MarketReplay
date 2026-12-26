"""Relocate a CLI-only installation and run the bundled acceptance exercise."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

cmake, build, *config = sys.argv[1:]
with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    prefix = root / "first prefix"
    args = [cmake, "--install", build, "--prefix", prefix]
    if config and config[0]:
        args.extend(["--config", config[0]])
    subprocess.run(args, check=True)
    moved = root / "relocated"
    prefix.rename(moved)
    package = moved / "share/marketreplay"
    for item in ("LICENSE", "THIRD_PARTY_NOTICES.md", "examples/acceptance/README.md"):
        if not (package / item).is_file():
            raise RuntimeError(f"missing {item}")
    # The installed museum must be usable without the original tree or demo binary.
    museum = package / "examples/museum"
    subprocess.run([moved / "bin/marketreplay", "museum", "verify", "H002",
                    "--catalog", museum / "catalog.json", "--dir", "dispatch"], check=True, cwd=root)
    subprocess.run([moved / "bin/marketreplay", "museum", "verify", "S002",
                    "--dir", "callbacks"], check=True, cwd=root)
    if not (root / "callbacks/review/report.html").is_file():
        raise RuntimeError("missing offline review")
    # The exercise must not need the source tree, Git, demo binary or PYTHONPATH.
    subprocess.run([sys.executable, "-I", package / "examples/acceptance/check.py",
                    moved / "bin/marketreplay"], check=True, cwd=root,
                   env={"PATH": os.environ["PATH"], "HOME": work, "TMPDIR": work})
