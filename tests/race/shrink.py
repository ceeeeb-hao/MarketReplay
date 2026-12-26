"""Black-box acceptance of reduction, transfer and independent verification."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory

from nautilus5429 import write_case

CLI = Path(sys.argv[1]).resolve()
FIX = Path(__file__).parent / "fixtures"


def read(path):
    return json.loads(path.read_text(encoding="utf8"))


def lines(path):
    return [json.loads(line) for line in path.read_text(encoding="utf8").splitlines()]


def invoke(rc, action, *opts, cwd=None):
    p = subprocess.run([CLI, "race", action, *opts], capture_output=True, timeout=30, cwd=cwd)
    assert p.returncode == rc, (action, opts, p.returncode, p.stderr, p.stdout[:500])
    if rc >= 2:
        assert p.stderr and not p.stdout
        return p.stderr.decode()
    return json.loads(p.stdout)


def shrink(case, out, *options):
    return invoke(1, "shrink", "--case", case, "--dir", out, *options)


def reseal(path, name):
    m = read(path / "manifest.json")
    m["sha256"][name] = hashlib.sha256((path / name).read_bytes()).hexdigest()
    (path / "manifest.json").write_text(json.dumps(m))


def noisy(root):
    src, out = root / "long", root / "small"
    shutil.copytree(FIX / "noisy", src)
    result = shrink(src, out)
    assert result["status"] == "one_minimal"
    assert (result["original_events"], result["events"]) == ("9", "2")
    sig = result["signature"]
    assert sig["trigger"] == "T" and sig["settled"]["known"] == "4"
    assert [v["check"] for v in sig["issues"]] == ["Q3", "Q4"]
    assert sig["issues"][1]["excess"] == "4"
    mapping = read(out / "mapping.json")
    assert {k for k, v in mapping.items() if v["reduced"]} == {"F", "T"}
    assert mapping["F"]["original"]["position"] == "6"
    assert mapping["F"]["reduced"] == {"position": "2", "tie": "1", "at": "4"}
    log = read(out / "reduction.json")
    assert [a["stage"] for a in log["attempts"] if a["accepted"]] == [
        "suffix", "order", "work", "queue"]
    assert all(a["accepted"] or a["reason"] for a in log["attempts"])
    assert lines(out / "events.jsonl")[1]["start_ts"] == "3"
    assert not any(str(root) in f.read_text() for f in out.iterdir())
    # Force a separate process to use only the copied bundle.
    with TemporaryDirectory() as tmp:
        isolated = Path(tmp)
        shutil.copytree(out, isolated / "copy")
        shutil.rmtree(src)
        report = invoke(0, "verify", "--dir", "copy", cwd=isolated)
        assert report["signature"] == sig and report["status"] == "verified"
        for code, policy, file in [(1, "eager/1", "failure.json"), (0, "guarded/1", "control.json")]:
            observed = invoke(code, "replay", "--case", "copy", "--consumer", policy, cwd=isolated)
            assert observed == read(out / file)
    invoke(2, "shrink", "--case", FIX / "C", "--dir", out)
    # Independent single-deletion check. T alone still triggers Q4 but never settles.
    for i in (0, 1):
        part = root / f"remove-{i}"
        part.mkdir()
        e, c = lines(out / "events.jsonl")[i], lines(out / "schedule.jsonl")[i]
        write_case(part, read(out / "case.json"), [e], [dict(c, tie="0")])
        rejected = shrink(part, part / "invalid")
        assert rejected["status"] == "not_reducible" and not (part / "invalid").exists()


def trace_cases(root):
    for mode in ("fixed", "partial"):
        case = FIX / ("tie" if mode == "fixed" else "A")
        opts = [] if mode == "fixed" else ["--mode", mode, "--exchange", "F,T"]
        search, dest = root / (mode + "-search"), root / mode
        invoke(1, "explore", "--case", case, "--dir", search, *opts)
        failed = search / "violation.json"
        result = shrink(case, dest, "--trace", failed)
        assert result["signature"]["issues"][1]["excess"] == "4"
        assert invoke(0, "verify", "--dir", dest)["status"] == "verified"
        assert read(dest / "case.json")["clock"] == (
            "logical-step" if mode == "partial" else "virtual-ms")
        assert shrink(case, root / "unused", "--trace", search / "normal.json")["status"] == "not_reducible"
        bad = read(failed)
        bad["choices"][0]["enabled"] = ["T"]
        failed.write_text(json.dumps(bad))
        invoke(2, "shrink", "--case", case, "--trace", failed, "--dir", root / "unused")


def dependencies(root):
    src, out = root / "linked", root / "closure"
    src.mkdir()
    m = read(FIX / "noisy/case.json")
    events = lines(FIX / "noisy/events.jsonl")
    # The fill needs a source and a wait, the terminal needs an identity
    # mapping and creation. Retain every edge, including transitive ones.
    links = {"P1": "N1", "T": "P1", "P2": "N2", "F": "P2"}
    for e in events:
        if e["event_id"] in links:
            e["requires"] = [dict(event_id=links[e["event_id"]], basis="hard")]
    write_case(src, m, events, lines(FIX / "noisy/schedule.jsonl"))
    assert shrink(src, out)["events"] == "6"
    kept = lines(out / "events.jsonl")
    assert {e["event_id"]: e["requires"][0]["event_id"] for e in kept if "requires" in e} == links
    invoke(0, "verify", "--dir", out)
    # Remove a prerequisite and recompute digests. The parser must still reject it.
    for name in ("events.jsonl", "schedule.jsonl"):
        path = out / name
        path.write_text("".join(json.dumps(r) + "\n" for r in lines(path) if r["event_id"] != "N1"))
        reseal(out, name)
    assert "missing predecessor" in invoke(2, "verify", "--dir", out)

    # Two independent mandatory predecessors can share a callback instant.
    # Group sources without reversing either hard edge.
    prefix, mid, terminal, fill = (events[i] for i in (0, 3, 2, 5))
    rows = [prefix, mid, terminal, fill]
    for i, row in enumerate(rows):
        row.update(end_ts="4", source="AB"[i % 2], source_seq=str(i + 1))
    fill["start_ts"] = "3"
    terminal["requires"][0]["event_id"] = "N1"
    fill["requires"][0]["event_id"] = "N2"
    write_case(src, m, rows, [dict(event_id=e["event_id"], at="4", tie=str(i))
                              for i, e in enumerate(rows)])
    reduced = root / "coalesced"
    shrink(src, reduced)
    log = read(reduced / "reduction.json")
    assert (log["original_switches"], log["switches"]) == ("3", "1")
    invoke(0, "verify", "--dir", reduced)


def same_failure(root):
    # Both shortcuts still settle at four lots and fail Q3 and Q4. Neither
    # can stand in for the original trigger and the original excess.
    src = root / "similar"
    src.mkdir()
    m = read(FIX / "noisy/case.json")
    _, _, terminal, _, _, fill, _, retry, _ = lines(FIX / "noisy/events.jsonl")
    retry["end_ts"] = "5"
    first = dict(fill, event_id="first", source="early", trade_id="T0", qty="1",
                 start_ts="1", end_ts="2")
    late = dict(first, event_id="again", source_seq="2", start_ts="5", end_ts="6")
    for name, events, kept, excess in [
        ("trigger", [terminal, retry, fill], ["T", "F"], "4"),
        ("amount", [first, terminal, late, fill], ["first", "T", "F"], "3"),
    ]:
        if name == "amount":
            fill["qty"] = "3"
            m["facts"]["fills"] = [dict(trade_id="T0", qty="1"), dict(trade_id="T1", qty="3")]
        choices = [dict(event_id=e["event_id"], at=e["end_ts"], tie="0") for e in events]
        write_case(src, m, events[1:], choices[1:])
        shortcut = invoke(1, "replay", "--case", src)
        assert shortcut["final"]["known"] == "4"
        assert [v["check"] for v in shortcut["violations"]] == ["Q3", "Q4"]
        write_case(src, m, events, choices)
        out = root / name
        sig = shrink(src, out)["signature"]
        assert sig["trigger"] == "T" and sig["issues"][1]["excess"] == excess
        assert [e["event_id"] for e in lines(out / "events.jsonl")] == kept
        invoke(0, "verify", "--dir", out)


def controls(root):
    timed = root / "timed"
    invoke(1, "explore", "--case", FIX / "C", "--timer-ms", "1", "--dir", timed)
    held = shrink(FIX / "C", root / "timer-control", "--trace", timed / "violation.json")
    assert held["status"] == "not_reducible" and "timer" in held["reason"]
    cautious = shrink(FIX / "C", root / "cautious", "--consumer", "cautious/1")
    assert [i["check"] for i in cautious["signature"]["issues"]] == ["Q3"]
    assert cautious["signature"]["settled"]["intended"] == "0"
    assert shrink(FIX / "C", root / "clean", "--consumer", "guarded/1")["status"] == "not_reducible"
    for option, value in (("--max-attempts", "1"), ("--timeout-ms", "0")):
        out = root / option
        result = shrink(FIX / "noisy", out, option, value)
        assert result["status"] == "reduced" and result["stop"] == option[2:].replace("-", "_")
        assert invoke(0, "verify", "--dir", out)["reduction"] == "reduced"
        log = read(out / "reduction.json")
        log.update(status="one_minimal", stop=None)
        (out / "reduction.json").write_text(json.dumps(log))
        reseal(out, "reduction.json")
        assert "single deletion" in invoke(2, "verify", "--dir", out)

    # An explicit timeout between T and F means the guard cannot align.
    m = read(FIX / "C/case.json")
    events = lines(FIX / "C/events.jsonl")
    timer = dict(events[1], event_id="X", kind="timeout", source="timer", end_ts="5")
    del timer["cumulative"]
    steps = lines(FIX / "C/schedule.jsonl")
    steps.insert(1, dict(event_id="X", at="5", tie="0"))
    src = root / "timeout"
    src.mkdir()
    write_case(src, m, events + [timer], steps)
    rejected = shrink(src, root / "not-safe")
    assert rejected["status"] == "not_reducible" and "guarded" in rejected["reason"]


def long_case(root):
    case = root / "many"
    case.mkdir()
    m = read(FIX / "noisy/case.json")
    other, _, t, _, _, f, *_ = lines(FIX / "noisy/events.jsonl")
    events = [t]
    for i in range(1000):
        key = dict(other["order_key"], order_id=f"other-{i}")
        events.append(dict(other, order_key=key, event_id=f"noise-{i}",
                           source_seq=str(i + 1), end_ts="5"))
    events.append(f)
    choices = [dict(event_id=e["event_id"], at=e["end_ts"],
                    tie=str(i - 1) if e["kind"] == "context" else "0")
               for i, e in enumerate(events)]
    write_case(case, m, events, choices)
    out = root / "many-reduced"
    summary = shrink(case, out, "--max-attempts", "10")
    assert (summary["original_events"], summary["events"]) == ("1002", "2")
    assert summary["status"] == "one_minimal"
    invoke(0, "verify", "--dir", out)


def tamper(root):
    for file in ("schedule.jsonl", "events.jsonl", "mapping.json", "failure.json", "expected.json"):
        out = root / ("bad-" + file)
        shutil.copytree(root / "small", out)
        (out / file).write_bytes(b"{}\n")
        assert "digest" in invoke(2, "verify", "--dir", out)
    out = root / "version"
    shutil.copytree(root / "small", out)
    manifest = read(out / "manifest.json")
    (out / "manifest.json").write_text(json.dumps(dict(manifest, tool="999")))
    assert "incompatible" in invoke(2, "verify", "--dir", out)
    (out / "manifest.json").write_text(json.dumps(manifest))
    expected = read(out / "expected.json")
    expected["issues"][1]["excess"] = "5"
    (out / "expected.json").write_text(json.dumps(expected))
    reseal(out, "expected.json")
    assert "signature" in invoke(2, "verify", "--dir", out)


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    with TemporaryDirectory() as tmp:
        for suite in (noisy, trace_cases, dependencies, same_failure, controls, tamper, long_case):
            suite(Path(tmp))
            print("PASS", suite.__name__)
