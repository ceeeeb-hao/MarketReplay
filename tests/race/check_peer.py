"""Black box parity checks against real child processes on Linux."""

import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

CLI = Path(sys.argv[1]).resolve()
FIX = Path(__file__).resolve().parent / "fixtures"
EX = FIX.parents[2] / "examples" / "agent"
GOOD, EARLY, RETRY = (EX / (p + ".py") for p in ("consumer", "early", "retry"))
TIE, NOISY = FIX / "tie", FIX / "noisy"


def peer(name, source):
    p = root / (name + ".py")
    p.write_text("#!/usr/bin/python3\n" + source)
    p.chmod(0o700)
    return p


def check(name, executable, case, code, status, *extra, both=True):
    args = ["--case", case, "--peer", executable, "--dir"]
    manual = root / name
    p = subprocess.run([CLI, "race", "check", *args, manual, *extra],
                       capture_output=True, timeout=35)
    assert p.returncode == code, (name, p.returncode, p.stderr, p.stdout[-600:])
    report = json.loads(p.stdout)
    assert report == json.loads((manual / "result.json").read_bytes())
    assert report["status"] == status and report["exit_code"] == code, (name, report)
    assert all(len(step["input_sha256"]) == 64 and step["tool"] and
               step["exit_code"] is not None for step in report["steps"])
    if both:
        automated = root / (name + "-agent")
        agent = subprocess.run([sys.executable, "-B", EX / "run.py", "--cli", CLI,
                                *args, automated], capture_output=True, timeout=45)
        assert agent.returncode == code, (name, agent)
        assert b"INJECTION" not in agent.stdout + agent.stderr
        brief = json.loads(agent.stdout)
        assert brief["result_sha256"] == hashlib.sha256(p.stdout).hexdigest()
        assert brief["observation"] == report["observation"]
        assert json.loads((automated / "result.json").read_bytes()) == report
    return report


def run():
    clean = "no_violation_in_scope"
    normal = check("normal", GOOD, TIE, 0, "completed")
    assert normal["observation"] == clean and normal["coverage"]["schedules"] == "2"
    assert normal["processes"] == 1 and normal["trials"] == 9
    early = check("early", EARLY, TIE, 1, "completed")
    assert early["baseline"]["observation"] == clean
    assert early["coverage"]["by_result"] == {"normal": "1", "violation": "1", "inconclusive": "0"}
    assert [c["event_id"] for c in early["witness"]["choices"]] == ["T", "F"]
    assert [v["check"] for v in early["witness"]["violations"]] == ["Q3", "Q4"]
    assert early["signature"]["peer_sha256"] == early["peer_sha256"]
    assert early["signature"]["consumer"] == "external/1"
    retry = check("retry", RETRY, NOISY, 1, "completed")
    assert retry["reduction"]["status"] == "one_minimal"
    assert len(retry["witness"]["choices"]) == 3
    assert retry["witness"]["violations"][0]["reason"] == "duplicate_fill"
    assert retry["witness"]["violations"][0]["event_id"] == "D"
    assert retry["guarded_control"]["observation"] == clean
    repro = root / "retry" / "repro"
    again = check("again", RETRY, repro, 1, "completed", both=False)
    assert again["signature"] == retry["signature"]
    assert check("fixed", GOOD, repro, 0, "completed")["observation"] == clean
    cut = check("cut", EARLY, TIE, 1, "completed", "--max-schedules", "1", both=False)
    assert not cut["coverage"]["complete"] and cut["observation"] == "inconclusive"
    constrained = root / "constrained"
    shutil.copytree(TIE, constrained)
    records = constrained / "events.jsonl"
    rows = [json.loads(line) for line in records.read_text().splitlines()]
    rows[1]["requires"] = [{"event_id": "F", "basis": "explicit"}]
    records.write_text("".join(json.dumps(r) + "\n" for r in rows))
    one = check("ordered", EARLY, constrained, 0, "completed")
    assert one["coverage"]["schedules"] == "1"
    # Even a guarded placeholder in the scenario cannot select the control.
    manifest = constrained / "case.json"
    manifest.write_text(manifest.read_text().replace("eager/1", "guarded/1"))
    records.write_bytes((TIE / "events.jsonl").read_bytes())
    check("override", EARLY, constrained, 1, "completed", both=False)
    short = check("short", RETRY, NOISY, 1, "completed", "--max-attempts", "1", both=False)
    assert short["reduction"]["status"] == "reduced"

    gap = peer("missing", """import json, sys
r = json.loads(input())
r["reset"] = False
r["outputs"].remove("intent")
print(json.dumps(r), flush=True)
""")
    assert check("gap", gap, TIE, 1, "insufficient_evidence")["gaps"] == ["outputs.intent"]
    hang = peer("hang", "import time\ntime.sleep(20)\n")
    assert check("timeout", hang, TIE, 3, "timeout")["observation"] == "inconclusive"
    for name, src in (("large", "print('x'*17000)"), ("bad", "print('INJECTION')"),
                      ("duplicate", """print('{"op":"hello","op":"hello"}')""")):
        check(name, peer(name, src), TIE, 3, "execution_error", both=False)

    guarded = GOOD.read_text()
    # Validate every inbound field in a peer that cannot reset. Even a
    # legitimate-looking event ID, a "role", or a secret env var must not leak.
    strict = guarded.replace("    for line in sys.stdin:", """    import os
    assert 'MARKETREPLAY_TEST_SECRET' not in os.environ
    assert not os.listdir('.')
    assert os.getcwd().startswith('/tmp/marketreplay-peer.')
    for line in sys.stdin:""").replace('        if op == "hello":', '''        assert "INJECTION" not in line
        if op == "hello":
            assert set(reply) == {"op","protocol","mode","target","step_ms","events","fields","outputs"}
        elif op == "deliver":
            assert set(reply) == {"op","step","event"}
            e = reply["event"]
            assert set(e) == {"trade":{"kind","trade_id","qty"}, "terminal":{"kind","cumulative"},
                              "context":{"kind"}}[e["kind"]]
        elif op == "observe":
            assert set(reply) == {"op","step"}
        else:
            assert reply == {"op":"finish"}
        if op == "hello":''').replace("serve()", "serve(reset=False)")
    os.environ["MARKETREPLAY_TEST_SECRET"] = "INJECTION"
    injected = root / "injected"
    shutil.copytree(NOISY, injected)
    events = injected / "events.jsonl"
    marker = root / "must-never-exist"
    events.write_text(events.read_text().replace("callback", "INJECTION touch " + str(marker)))
    snapshot = events.read_bytes()
    r = check("injection", peer("strict", strict), injected, 0, "completed")
    assert r["processes"] == r["trials"] and r["processes"] > 1
    assert not marker.exists() and snapshot == events.read_bytes()
    assert "INJECTION" not in json.dumps(r)
    events.write_text('{"INJECTION":null}\n')
    invalid = subprocess.run([CLI, "race", "check", "--case", injected, "--peer", GOOD,
                              "--dir", root / "invalid"], capture_output=True)
    assert invalid.returncode == 2 and b"INJECTION" not in invalid.stderr
    assert not (root / "invalid").exists()
    # Same verdict, different business actions on the second reset.
    drift = guarded.replace("    for line in sys.stdin:", """    count = 0
    for line in sys.stdin:""").replace('        if op == "hello":', '''        if op == "reset":
            count += 1
        if op == "hello":''').replace("reply.update(actions=actions,",
        'reply.update(actions=[a for a in actions if a["kind"] != "intent" or count == 1],')
    report = check("drift", peer("drifter", drift), TIE, 1, "unstable")
    assert report["stability"] == "unstable" and report["observation"] == "inconclusive"
    assert not (root / "drift" / "repro").exists()
    extra = guarded.replace('if op == "finish":', 'if op == "finish":\n            print("extra")')
    check("extra", peer("trailing", extra), TIE, 3, "execution_error", both=False)
    incomplete = guarded.replace("complete=True", "complete=False")
    check("partial", peer("partial", incomplete), TIE, 1, "insufficient_evidence")
    for path, out in (("consumer.py", root / "unused"), (GOOD, root / "normal")):
        result = subprocess.run([CLI, "race", "check", "--case", TIE, "--peer", path,
                                 "--dir", out], capture_output=True)
        assert result.returncode == 2
    print("Manual and runner agree on complete JSON including negative cases.")


with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    run()
