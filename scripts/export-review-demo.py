"""Refresh the offline README example from the built-in public S002 fixture."""
from pathlib import Path
import subprocess
import sys
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo


def export(cli):
    dest = Path(__file__).resolve().parents[1] / "docs" / "demo"
    dest.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp) / "demo"
        subprocess.run([cli, "museum", "verify", "S002", "--dir", out], check=True)
        data = (out / "review" / "report.html").read_bytes()
    page = dest / "order-race.html"
    page.write_bytes(data)
    # GitHub can serve raw HTML as text. Keep a one-click download alongside
    # the inspectable page. A fixed timestamp avoids local build metadata.
    with ZipFile(page.with_suffix(".zip"), "w") as archive:
        info = ZipInfo(page.name)
        info.create_system = 3
        info.external_attr = 0o100644 << 16
        archive.writestr(info, data, compress_type=ZIP_DEFLATED, compresslevel=9)


if __name__ == "__main__":
    export(Path(sys.argv[1]).resolve(strict=True))
