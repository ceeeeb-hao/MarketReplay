"""Check captured publications independently of the Rust witness (Python 3.8+)."""

import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent


def expected_trace(version):
    expected = json.loads((HERE / "expected.json").read_text(encoding="utf8"))
    trade = {"kind": "trade", "id": 19209006902, "qty": "0.0400", "venue_ms": 1777941383899}
    terminal = {"kind": "terminal", "filled": "0.0400", "venue_ms": 1777941383900}
    cases = {
        "terminal_first": [terminal, trade],
        "fill_first": [trade, terminal],
        "zero_fill": [dict(terminal, filled="0")],
    }
    rows = []
    for case, frames in cases.items():
        seq = 0
        for step, frame in enumerate(frames, 1):
            publications = []
            for kind in expected[case][version][step - 1]:
                seq += 1
                event = {"kind": kind, "seq": seq}
                if kind == "OrderFilled":
                    event.update(qty=trade["qty"], trade=str(trade["id"]),
                                 venue_ns=trade["venue_ms"] * 1000000)
                elif kind == "OrderCanceled":
                    event.update(venue_ns=terminal["venue_ms"] * 1000000)
                else:
                    raise ValueError(f"Unexpected expected event {kind}")
                publications.append(event)
            rows.append({"case": case, "step": step, "input": frame, "published": publications})
    return rows


def verify(out):
    for version in ("parent", "fixed"):
        expected = expected_trace(version)
        for index in range(1, 4):
            path = out / version / f"run-{index}.json"
            actual = json.loads(path.read_text(encoding="utf8"))
            if len(actual) != len(expected):
                raise ValueError(f"{path}: expected exactly {len(expected)} drains")
            for observed, wanted in zip(actual, expected):
                if observed != wanted:
                    raise ValueError(f"{path}: expected {wanted}, got {observed}")
        print(f"PASS {version}: 3 processes x 3 cases, 5 drains per process")
    print("First difference: terminal_first step 1 (OrderCanceled vs empty)")


if __name__ == "__main__":
    verify(Path(sys.argv[1]))
