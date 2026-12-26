"""Offline review acceptance, using the CLI replay as the independent source of results."""
import json
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from nautilus5429 import convert, write_case

CLI = Path(sys.argv[1]).resolve()
FIX = Path(__file__).parent / "fixtures"


def invoke(*args, rc=0):
    p = subprocess.run([CLI, "race", *args], capture_output=True, timeout=30)
    assert p.returncode == rc, (args, p.returncode, p.stderr, p.stdout[:200])
    if rc < 2:
        return json.loads(p.stdout)
    assert p.stderr and not p.stdout


def read(path):
    return path.read_text(encoding="utf8")


def fixture(name):
    folder = FIX / name
    return (json.loads(read(folder / "case.json")),
            *[[json.loads(line) for line in read(folder / f"{file}.jsonl").splitlines()]
              for file in ("events", "schedule")])


def render(folder, out, second=None):
    options = ["--compare", second] if second else []
    result = invoke("report", "--case", folder, *options, "--dir", out)
    assert result["status"] == "rendered"
    assert sorted(f.name for f in out.iterdir()) == sorted(result["files"])
    page = read(out / "report.html")
    data = json.loads(read(out / "report.json"))
    md = read(out / "report.md")
    assert data == json.loads(re.search(r'id="data">(.*?)</script>', page, re.S)[1])
    assert data["schema"] == "race-review/1"
    assert data["executor_diagnosis"] is None
    assert "<noscript>" in page and "订单复盘" in page
    assert "default-src 'none'" in page and "connect-src 'none'" in page
    assert not re.search(r'https?://|<script\s+src|fetch\(|XMLHttpRequest', page)
    for case in data["cases"]:
        for field in ("unit", "clock", "mode", "consumer"):
            assert case[field] in md
        assert json.dumps(case["scope"], separators=(",", ":")) in md
        for row in case["baseline"]["rows"]:
            assert f"| {row['id']} | {row['line']} | {row['at']} |" in md
        for side in ("primary", "control"):
            report = case["baseline"][side]
            if report:
                assert report["observation"] in md
                assert all(issue["reason"] in md for issue in report["issues"])
    return data["cases"]


def pair(root):
    b, c = render(FIX / "B", root / "pair", FIX / "C")
    # The downloadable README example must be exactly the real offline export.
    sample = FIX.parents[2] / "docs" / "demo" / "order-race.html"
    page = (root / "pair/report.html").read_bytes()
    assert page == sample.read_bytes(), "run scripts/export-review-demo.py with the new CLI"
    with ZipFile(sample.with_suffix(".zip")) as download:
        assert download.namelist() == [sample.name] and download.read(sample.name) == page
    for item, case, pattern, transit, queue in [
        (b, "B", "late_arrival", "6", "0"), (c, "C", "ready_queue", "1", "5")
    ]:
        assert item["example"] == case
        v = item["baseline"]
        primary, guard = v["primary"], v["control"]
        assert (item["target"], item["filled"], item["limit"]) == ("10", "4", "6")
        assert [i["check"] for i in primary["issues"]] == ["Q3", "Q4"]
        assert (primary["known"], primary["intended"], primary["excess"]) == ("0", "10", "4")
        assert (guard["notify"], guard["wait"], guard["intended"]) == ("7", "3", "6")
        t, f = v["rows"]
        assert (t["line"], f["line"], t["original"], f["original"]) == ("2", "1", "1", "2")
        assert f["timing"] == dict(pattern=pattern, transit_ms=transit, queue_ms=queue, service_ms="1")
        for x in item["experiments"]:
            # Reconstruct a fresh input from scratch and check each simulation.
            m, events, _ = fixture(case)
            ready = int(events[0]["ready_ts"])
            start = ready + int(x["queue_ms"])
            events[0].update(start_ts=str(start), end_ts=str(start + 1))
            ids = ["F", "T"] if x["order"] == "fill_first" else ["T", "F"]
            steps = [dict(event_id=k, at=str(start + 1) if k == "F" else "4",
                          tie=str(i if start + 1 == 4 else 0)) for i, k in enumerate(ids)]
            write_case(root, m, events, steps)
            for side, policy in (("primary", "eager/1"), ("control", "guarded/1")):
                r = invoke("replay", "--case", root, "--consumer", policy,
                           rc=int(side == "primary" and ids[0] == "T"))
                assert r["checks"] == x[side]["checks"]
                assert r["final"]["intended"] == x[side]["intended"]
                for row, step in zip(x["rows"], r["timeline"]):
                    assert (row["id"], row["at"]) == (step["event"]["event_id"], step["choice"]["at"])
                    assert row[side]["before"] == step["before"] and row[side]["after"] == step["after"]
    assert len(b["experiments"]) == 11 and len(c["experiments"]) == 12
    assert b["experiments"][0]["primary"]["excess"] == "4"
    assert [(v["queue_ms"], v["primary"]["excess"]) for v in c["experiments"] if v["tie"]] == [
        ("2", "0"), ("2", "4")]
    invoke("report", "--case", FIX / "B", "--dir", root / "pair", rc=2)
    invoke("report", "--case", FIX / "B", "--consumer", "eager/1", "--dir", root / "unused", rc=2)


def evidence(root):
    for name in ("B", "C"):
        m, events, steps = fixture(name)
        for field in ("send_ts", "recv_ts", "ready_ts", "start_ts"):
            del events[0][field]
        write_case(root, m, events, steps)
        out = root / ("blind" + name)
        case, = render(root, out)
        assert not case["experiments"]
        assert case["baseline"]["rows"][1]["timing"]["pattern"] == "unknown"
        assert "Indistinguishable / 无法区分" in read(out / "report.md")
    m, events, steps = fixture("C")
    del events[0]["send_ts"]
    events[0]["requires"] = [{"event_id": "T", "basis": "mandatory"}]
    write_case(root, m, events, steps)
    case, = render(root, root / "partial")
    f = case["baseline"]["rows"][1]
    assert "transit_ms" not in f["timing"] and f["requires"] == ["T"]
    assert all(x["order"] == "terminal_first" for x in case["experiments"])

    convert(root)
    old, fixed = render(root / "parent/terminal_first", root / "history", root / "fixed/terminal_first")
    for case in (old, fixed):
        assert not case["experiments"] and case["baseline"]["control"] is None
        assert case["baseline"]["primary"]["excess"] is None and case["limit"] is None
        assert not any("timing" in row for row in case["baseline"]["rows"])
    assert old["baseline"]["primary"]["issues"][0]["check"] == "Q3"
    assert fixed["baseline"]["primary"]["observation"] == "no_violation_in_scope"


def privacy(root):
    m, events, steps = fixture("C")
    secret = "PRIVATE</script><script>alert(1)</script> C:/Users/account"
    m["order_key"]["account"] = m["origin"] = m["unit"] = secret
    events[0]["event_id"] = steps[1]["event_id"] = secret
    for e in events:
        e["work_id"] = e["order_key"]["account"] = secret
    out = root / "redacted"
    write_case(root, m, events, steps)
    case, = render(root, out)
    assert case["baseline"]["rows"][1]["id"] == "event-1"
    assert case["unit"] == "unit"
    for file in out.iterdir():
        assert "PRIVATE" not in read(file) and str(root) not in read(file)


def ranges(root):
    m, events, _ = fixture("noisy")
    rows = [dict(events[0], source_seq=str(i+1), event_id=f"N{i}") for i in range(80)]
    rows.extend([events[2], events[5]])
    steps = [dict(event_id=e["event_id"], at=e["end_ts"], tie=str(i if i < 80 else 0))
             for i, e in enumerate(rows)]
    write_case(root, m, rows, steps)
    case, = render(root, root / "window")
    v = case["baseline"]
    hidden = {i for a, b in v["omitted"] for i in range(int(a), int(b) + 1)}
    shown = {int(row["position"]) for row in v["rows"]}
    assert hidden and not (hidden & shown) and hidden | shown == set(range(1, 83))
    assert 81 in shown and v["primary"]["excess"] == "4"

    bundle = root / "small"
    invoke("shrink", "--case", FIX / "noisy", "--dir", bundle, rc=1)
    case, = render(bundle, bundle / "review")
    assert case["bundle"] and case["original_count"] == "9" and not case["experiments"]
    assert [r["original"] for r in case["baseline"]["rows"]] == ["3", "6"]
    invoke("verify", "--dir", bundle)
    (bundle / "mapping.json").write_text("{}")
    invoke("report", "--case", bundle, "--dir", root / "invalid", rc=2)
    assert not (root / "invalid").exists()


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    with TemporaryDirectory() as tmp:
        for test in (pair, evidence, privacy, ranges):
            test(Path(tmp))
            print("PASS", test.__name__)
