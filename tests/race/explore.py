"""Check the complete path language with a permutation filter independent of DFS."""
import copy
from itertools import permutations
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from nautilus5429 import convert, write_case

CLI = Path(sys.argv[1]).resolve()
FIX = Path(__file__).parent / "fixtures"
PASS = "no_violation_in_scope"


def invoke(case, *args, rc=0, command="explore"):
    p = subprocess.run([CLI, "race", command, "--case", case, *args],
                       capture_output=True, timeout=30)
    assert p.returncode == rc, (args, rc, p.returncode, p.stderr, p.stdout[:500])
    if rc >= 2:
        assert p.stderr and not p.stdout
        return None
    report = json.loads(p.stdout)
    assert (report["observation"] == PASS) == (rc == 0)
    return report


def explore(case, dest, *args, rc=0):
    summary = invoke(case, "--dir", dest, *args, rc=rc)
    assert summary == json.loads((dest / "exploration.json").read_text())
    assert summary["schema"] == "race-exploration/1"
    assert json.loads((dest / "baseline.json").read_text()) == invoke(
        case, command="replay", rc=int(summary["baseline"]["observation"] != PASS))
    paths = [json.loads(line) for line in (dest / "paths.jsonl").read_text().splitlines()]
    assert len(paths) == int(summary["coverage"]["schedules"])
    for kind in summary["representatives"]:
        file = dest / (kind + ".json")
        trace = json.loads(file.read_text())
        assert trace in paths
        report = invoke(case, "--trace", file, command="replay", rc=int(kind != "normal"))
        assert report["verified_trace"] is True and report["case"]["mode"] == "counterfactual"
        assert report["observation"] == trace["observation"]
    return summary, paths


def orders(paths):
    return [tuple(c["event_id"] for c in p["choices"]) for p in paths]


def inputs():
    base = FIX / "tie"
    def rows(name):
        return [json.loads(line) for line in (base / name).read_text().splitlines()]
    return json.loads((base / "case.json").read_text()), rows("events.jsonl"), rows("schedule.jsonl")


def tie(root):
    source = FIX / "tie"
    summary, paths = explore(source, root / "both", rc=1)
    assert orders(paths) == [("F", "T"), ("T", "F")]
    assert summary["coverage"]["complete"] and summary["first_business_difference"]["step"] == "1"
    a, b = (summary["representatives"][k] for k in ("normal", "violation"))
    assert (a["final"]["intended"], b["final"]["intended"]) == ("6", "10")
    assert [v["check"] for v in b["violations"]] == ["Q3", "Q4"]
    assert b["violations"][1]["excess"] == "4" and b["failure_prefix"] == ["T"]
    assert paths[1]["choices"][0]["enabled"] == ["F", "T"]
    assert paths[1]["choices"][1]["enabled"] == ["F"]
    assert explore(source, root / "again", rc=1) == (summary, paths)
    guarded = invoke(source, "--consumer", "guarded/1")
    assert guarded["coverage"]["by_result"]["normal"] == "2"
    assert guarded["baseline"]["consumer"] == "eager/1"
    m, events, schedule = inputs()
    case = root / "scratch"
    case.mkdir()
    write_case(case, m, events[::-1], schedule)
    assert invoke(case, rc=1) == summary
    # A pinned initial one-lot credit is shared by both branches.
    m["facts"]["fills"] = [dict(trade_id="P", qty="1"), dict(trade_id="T1", qty="3")]
    events[0]["qty"] = "3"
    events.append(dict(events[0], event_id="P", source="prefix", work_id="W0",
                       trade_id="P", qty="1", start_ts="1", end_ts="2"))
    schedule.insert(0, dict(event_id="P", at="2", tie="0"))
    write_case(case, m, events, schedule)
    s, p = explore(case, root / "prefix", rc=1)
    assert orders(p) == [("P", "F", "T"), ("P", "T", "F")]
    assert s["first_business_difference"]["step"] == "2"
    assert p[1]["failure_prefix"] == ["P", "T"]
    events[1]["requires"] = [dict(event_id="F", basis="test fence")]
    write_case(case, m, events, schedule)
    assert invoke(case)["coverage"]["schedules"] == "1"
    events[0]["requires"] = [dict(event_id="T", basis="cycle")]
    write_case(case, m, events, schedule)
    invoke(case, rc=2)


def oracle(root):
    case = root / "dag"
    case.mkdir()
    m, events, choices = inputs()
    # Repeated deliveries have distinct IDs even when business effects coincide.
    for i, key in enumerate(("N", "U", "V"), 2):
        events.append(dict(events[0], event_id=key, work_id=key, source_seq=str(i)))
        choices.append(dict(event_id=key, at="4", tie=str(i)))
    original = tuple(c["event_id"] for c in choices)
    def check(name, edges, movable=None):
        write_case(case, m, events[::-1], choices)
        args = ["--consumer", "guarded/1"]
        if movable:
            args.extend(["--mode", "partial", "--exchange", ",".join(movable)])
        summary, paths = explore(case, root / name, *args)
        expected = []
        for order in permutations(original):
            if any(order.index(a) > order.index(b) for a, b in edges):
                continue
            if movable and any((order.index(x) < order.index(y)) !=
                               (original.index(x) < original.index(y))
                               for x in original if x not in movable for y in original):
                continue
            expected.append(order)
        assert orders(paths) == sorted(expected)
        assert summary["coverage"]["complete"] and summary["coverage"]["reduction"] == "none"
        for order, path in zip(orders(paths), paths):
            for i, step in enumerate(path["choices"]):
                options = {p[i] for p in expected if p[:i] == order[:i]}
                assert step["enabled"] == sorted(options)
        return len(paths)

    assert check("independent", []) == 120
    assert check("barrier", [], ["F", "T", "U", "V"]) == 4
    events[3]["requires"] = [dict(event_id="T", basis="explicit")]
    assert check("edge", [("T", "U")]) == 60
    m["fifo_sources"] = ["details"]
    assert check("fifo", [("T", "U"), ("F", "N"), ("N", "U"), ("U", "V")]) == 3


def clocks(root):
    partial = ("--mode", "partial", "--exchange", "T,F")
    assert invoke(FIX / "A")["coverage"]["schedules"] == "1"
    s, paths = explore(FIX / "A", root / "partial", *partial, rc=1)
    assert orders(paths) == [("F", "T"), ("T", "F")]
    r = invoke(FIX / "A", "--trace", root / "partial/violation.json", command="replay", rc=1)
    assert r["case"]["clock"] == "logical-step" and s["baseline"]["observation"] == PASS
    for row in r["timeline"]:
        assert "timing" not in row and "end_ts" not in row["event"]
        assert all("wait" not in a and "publish_ts" not in a for a in row["actions"])
    guarded = ("--consumer", "guarded/1", "--timer-ms")
    s, paths = explore(FIX / "C", root / "timer", *guarded, "3", rc=1)
    assert orders(paths) == [("T", "@timeout", "F"), ("T", "F")]
    assert paths[0]["choices"][0]["armed_until"] == "7"
    assert paths[0]["choices"][1]["timer"] == "fired"
    assert paths[1]["choices"][1]["timer"] == "cancelled"
    assert s["representatives"]["inconclusive"]["final"]["intended"] == "0"
    assert s["observation"] == "inconclusive" and s["coverage"]["complete"]
    assert invoke(FIX / "C", *guarded, "4")["coverage"]["by_result"]["normal"] == "1"
    assert invoke(FIX / "C", *guarded, "2", rc=1)["coverage"]["by_result"]["inconclusive"] == "1"
    assert invoke(FIX / "A", *guarded, "0")["coverage"]["schedules"] == "1"
    invoke(FIX / "C", *partial, "--timer-ms", "1", rc=2)
    invoke(FIX / "C", *guarded, str(2**64 - 1), rc=2)
    invoke(FIX / "C", "--mode", "partial", rc=2)
    invoke(FIX / "C", "--mode", "partial", "--exchange", "F,Z", rc=2)
    convert(root / "drains")
    invoke(root / "drains/parent/terminal_first", rc=2)


def budgets(root):
    case = FIX / "tie"
    for name, n in (("max-schedules", 1), ("max-depth", 1), ("max-events", 1), ("timeout-ms", 0)):
        s, p = explore(case, root / name, "--" + name, str(n), rc=1)
        c = s["coverage"]
        assert not c["complete"] and c["first_cut"]["reason"] == name.replace("-", "_")
        assert int(c["truncated_prefixes"]) == (2 if name == "max-depth" else 1)
        assert len(p) == int(name == "max-schedules")
        assert s["observation"] == "inconclusive"
    assert invoke(case, "--max-schedules", "2", rc=1)["coverage"]["complete"]
    # A confirmed failure must survive truncation even when no passing path
    # has been reached. Name the terminal first in lexical choice order.
    m, events, schedule = inputs()
    events[1]["event_id"] = schedule[1]["event_id"] = "Cancel"
    write_case(root / "scratch", m, events, schedule)
    s, paths = explore(root / "scratch", root / "bad-first", "--max-schedules", "1", rc=1)
    assert s["observation"] == "violation" and not s["coverage"]["complete"]
    assert orders(paths) == [("Cancel", "F")]
    invoke(case, "--dir", root / "both", rc=2)
    for value in ("-1", "01", "9999999999"):
        invoke(case, "--max-schedules", value, rc=2)


def reject_drift(root):
    case = FIX / "tie"
    file = root / "both/violation.json"
    invoke(case, "--trace", file, "--consumer", "guarded/1", command="replay", rc=2)
    invoke(FIX / "A", "--trace", file, command="replay", rc=2)
    base = json.loads(file.read_text())
    def reject(changed):
        bad = root / "bad.json"
        bad.write_text(json.dumps(changed))
        invoke(case, "--trace", bad, command="replay", rc=2)
    for k, v in (("enabled", ["T"]), ("at", "3"), ("tie", "1"), ("event_id", "N")):
        changed = copy.deepcopy(base)
        changed["choices"][0][k] = v
        reject(changed)
    reject(dict(base, choices=base["choices"][:1]))
    reject(dict(base, choices=base["choices"] * 2))
    reject(dict(base, report_sha256="wrong"))
    m, events, schedule = inputs()
    for field, value in (("consumer", "guarded/1"), ("checks", ["Q4"])):
        write_case(root / "scratch", dict(m, **{field: value}), events, schedule)
        invoke(root / "scratch", "--trace", file, command="replay", rc=2)


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    with TemporaryDirectory() as tmp:
        for suite in (tie, oracle, clocks, budgets, reject_drift):
            suite(Path(tmp))
            print("PASS", suite.__name__)
