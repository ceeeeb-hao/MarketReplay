"""Black-box tests. Only this oracle reads expected.json."""
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from nautilus5429 import convert, write_case

CLI = Path(sys.argv[1]).resolve()
FIX = Path(__file__).parent / "fixtures"
PASS, FAIL, GAP = "no_violation_in_scope", "violation", "inconclusive"


def read(path):
    def lines(name):
        return [json.loads(line) for line in (path / name).read_text().splitlines()]
    return json.loads((path / "case.json").read_text()), lines("events.jsonl"), lines("schedule.jsonl")


def run(path, status=0, policy=None):
    args = [str(CLI), "race", "replay", "--case", str(path)]
    if policy:
        args += ["--consumer", policy + "/1"]
    result = subprocess.run(args, capture_output=True, timeout=10)
    assert result.returncode == status, (args, result.returncode, result.stderr, result.stdout)
    if status >= 2:
        assert result.stderr and not result.stdout
        return
    report = json.loads(result.stdout)
    assert report["schema"] == "race-report/1" and report["execution"] == "completed"
    assert report["coverage"] == {"kind": "specified_order", "search": False, "schedules": "1"}
    assert (report["observation"] == PASS) == (status == 0)
    return report


def issues(report):
    return [v["check"] for v in report["violations"]]


def hand():
    for name in "ABC":
        path = FIX / name
        expected = json.loads((path / "expected.json").read_text())
        for policy in ("eager", "guarded"):
            want = expected[policy]
            report = run(path, int(bool(want["issues"])), policy)
            assert issues(report) == want["issues"]
            assert report["final"]["known"] == "4" and report["final"]["intended"] == want["intent"]
            assert report["gaps"] == []
            if want["issues"]:
                assert report["first_violation"]["at"] == "4"
                assert report["violations"][1]["excess"] == want["excess"]
            terminal, = [row for row in report["timeline"]
                         if any(a["kind"] == "terminal" for a in row["actions"])]
            assert terminal["choice"]["at"] == want["terminal_ms"]
            assert terminal["actions"][-2]["wait"] == want.get("wait_ms", "0")
            timing, = [row["timing"] for row in report["timeline"] if "timing" in row]
            assert timing["pattern"] == expected["timing"] and timing["queue_ms"] == expected["queue_ms"]
            assert timing["service_ms"] == "1"
    caught = run(FIX / "C", 1, "cautious")
    assert issues(caught) == ["Q3"] and caught["final"]["intended"] == "0"
    assert caught["checks"]["Q4"] == PASS and caught["final"]["reconciling"]


def variants(path):
    def replay(status=0, policy=None):
        write_case(path, m, events, order)
        return run(path, status, policy)

    m, events, order = read(FIX / "B")
    (path / "expected.json").write_text("this must never be parsed")
    baseline = replay(1)
    events.reverse()
    assert replay(1) == baseline  # event storage order is irrelevant
    for key in ("recv_ts", "ready_ts"):
        del events[1][key]
    blind = replay(1)
    assert blind["timeline"][1]["timing"]["pattern"] == "unknown"
    assert blind["timeline"][1]["timing"]["missing"] == ["recv_ts", "ready_ts"]
    assert blind["violations"] == baseline["violations"]
    del m["facts"]["fills"]
    partial = replay(1)
    assert issues(partial) == ["Q3"] and partial["checks"]["Q4"] == GAP
    assert partial["checks"]["Q1"] == GAP and partial["timeline"] == blind["timeline"]

    m, events, order = read(FIX / "C")
    m["mode"] = "counterfactual"
    events[0].update(start_ts="3", end_ts="4")
    order.reverse()
    order[0]["at"], order[1]["tie"] = "4", "1"
    assert replay()["final"]["intended"] == "6"
    order[0]["event_id"], order[1]["event_id"] = "T", "F"
    assert issues(replay(1)) == ["Q3", "Q4"]

    m, events, order = read(FIX / "A")
    m["facts"]["canceled"] = "5"
    assert issues(replay(1)) == ["Q1"]
    m["facts"]["canceled"] = "6"
    del events[1]["cumulative"]
    assert replay(1)["observation"] == GAP
    m, events, order = read(FIX / "B")
    events.pop(0)
    order.pop()
    assert replay(1, "guarded")["gaps"][0]["reason"] == "pending_terminal"
    events.append(dict(events[0], kind="timeout", source="timer", event_id="X", work_id="timer",
                       end_ts="8", requires=[dict(event_id="T", basis="timer armed")]))
    del events[-1]["cumulative"]
    order.append(dict(event_id="X", at="8", tie="0"))
    timeout = replay(1, "guarded")
    assert timeout["observation"] == GAP and timeout["final"]["reconciling"]
    assert timeout["final"]["intended"] == "0" and not timeout["final"]["terminal"]
    events.pop()
    order.pop()
    m["facts"].update(fills=[], cumulative="0", canceled="10")
    events[0]["cumulative"] = "0"
    assert replay(0, "guarded")["final"]["intended"] == "10"

    m, events, order = read(FIX / "B")
    m["facts"]["fills"] = [dict(trade_id=k, qty="2") for k in ("T1", "T2")]
    events[0]["qty"] = "2"
    for i, trade in enumerate(("T1", "T2"), 2):
        events.append(dict(events[0], trade_id=trade, event_id=trade, source_seq=str(i),
                           end_ts=str(6+i), work_id="trade-" + str(i)))
        order.append(dict(event_id=trade, at=str(6+i), tie="0"))
    events.append(dict(events[1], event_id="retry", source_seq="2", end_ts="10", work_id="retry"))
    order.append(dict(event_id="retry", at="10", tie="0"))
    m["fifo_sources"] = ["details"]
    steps = replay(0, "guarded")["timeline"]
    assert [len(row["actions"]) for row in steps] == [0, 1, 0, 3, 0]
    assert steps[3]["actions"][1]["before"]["known"] == "4"
    assert steps[3]["after"]["intended"] == "6"
    events[2]["qty"] = "3"
    assert replay(1, "guarded")["first_violation"]["reason"] == "conflicting_trade"
    events[2]["qty"] = "2"
    events[0]["source_seq"], events[2]["source_seq"] = "2", "1"
    replay(2)
    del m["fifo_sources"]
    replay(0, "guarded")

    for field, value in (("qty", "0"), ("qty", "-1"), ("qty", "1.0"), ("qty", "04"),
                         ("qty", 4), ("qty", "18446744073709551616"), ("recv_ts", "3"),
                         ("event_id", "T"), ("run_id", "foreign"), ("requires", [{}]),
                         ("requires", [dict(event_id="absent", basis="hard")])):
        m, events, order = read(FIX / "A")
        events[0][field] = value
        replay(2)
    m, events, order = read(FIX / "A")
    events[1]["requires"] = [dict(event_id="F", basis="explicit")]
    replay()
    events[0]["requires"] = [dict(event_id="T", basis="explicit")]
    replay(2)
    del events[0]["requires"]
    order[1]["tie"] = "1"
    replay(2)
    order.pop()
    replay(2)
    run(path / "missing", 3)
    run(FIX / "A", 2, "invalid")


def history(root):
    convert(root)
    for version in ("parent", "fixed"):
        for scenario in ("terminal_first", "fill_first", "zero_fill"):
            bad = version == "parent" and scenario == "terminal_first"
            report = run(root / version / scenario, int(bad))
            assert report["checks"]["Q3"] == (FAIL if bad else PASS)
            assert report["checks"]["Q4"] == GAP and "intended" not in report["final"]
            if bad:
                assert report["first_violation"]["event_id"] == "frame-1"
                assert report["first_violation"]["declared"] == report["final"]["known"] == "400"
            if version == "fixed" and scenario == "terminal_first":
                assert report["timeline"][0]["actions"] == []
                assert [a["kind"] for a in report["timeline"][1]["actions"]] == ["trade","terminal"]
    path = root / "fixed" / "terminal_first"
    run(path, 2, "eager")
    m, events, order = read(path)
    m["checks"].append("Q4")
    write_case(path, m, events, order)
    assert run(path, 1)["observation"] == GAP
    m["checks"] = ["Q3"]
    del events[0]["published"]
    write_case(path, m, events, order)
    missing = run(path, 1)
    assert "actions" not in missing["timeline"][0] and missing["checks"]["Q3"] == GAP
    events[0]["published"] = []
    outputs = events[1]["published"]
    outputs.insert(1, dict(outputs[0], seq="2"))
    outputs[-1]["seq"] = "3"
    m["checks"].append("Q2")
    write_case(path, m, events, order)
    duplicated = run(path, 1)
    assert issues(duplicated) == ["Q2"] and duplicated["final"]["known"] == "400"
    assert duplicated["first_violation"]["reason"] == "duplicate_fill"


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    hand()
    with TemporaryDirectory() as directory:
        variants(Path(directory))
        history(Path(directory))
    print("Passed A/B/C, policy controls, incomplete and invalid inputs, and both #5429 revisions")
