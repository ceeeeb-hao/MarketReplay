"""Fast checks of the recorded traces and rejection paths; no Rust build."""

from contextlib import redirect_stdout
import hashlib
import io
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import run
from verify import verify


class EvidenceTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        recording = json.loads((run.HERE / "recorded.json").read_text(encoding="utf8"))
        for version, commit in run.REVISIONS.items():
            self.assertEqual(recording["versions"][version]["commit"], commit)
            folder = self.root / version
            folder.mkdir()
            # Expand one captured trace per version only to test the checker.
            # Repeated real executions are the job of run.py.
            for number in range(1, run.REPEATS + 1):
                run.save(folder / f"run-{number}.json", recording["traces"][version])
            # The original Linux JSON uses LF, including the final newline.
            trace = (folder / "run-1.json").read_text(encoding="utf8").encode("utf8")
            self.assertEqual(hashlib.sha256(trace).hexdigest(), recording["trace_sha256"][version])

    def test_recorded_observations(self):
        with redirect_stdout(io.StringIO()):
            verify(self.root)

    def test_drift_on_last_attempt(self):
        path = self.root / "fixed/run-3.json"
        rows = json.loads(path.read_text(encoding="utf8"))
        for change in ("reordered", "missing", "timestamp", "quantity", "channel"):
            with self.subTest(change=change):
                copy = json.loads(json.dumps(rows))
                events = copy[1]["published"]
                if change == "reordered":
                    events.reverse()
                elif change == "missing":
                    del copy[0]  # The empty drain is evidence too.
                elif change == "timestamp":
                    events[1]["venue_ns"] += 1
                elif change == "quantity":
                    events[0]["qty"] = "0.1000"
                else:
                    events[0]["kind"] = "FillReport"
                run.save(path, copy)
                with redirect_stdout(io.StringIO()), self.assertRaises(ValueError):
                    verify(self.root)

    def test_zero_selected_tests(self):
        def empty(argv, **options):
            print("test result: ok. 0 passed; 0 failed; 1595 filtered out",
                  file=options["stdout"])
            return subprocess.CompletedProcess(argv, 0)

        with patch.object(subprocess, "run", side_effect=empty):
            with self.assertRaisesRegex(ValueError, "exactly one test"):
                run.test(self.root, run.WITNESS, self.root / "empty.log", {})


if __name__ == "__main__":
    unittest.main()
