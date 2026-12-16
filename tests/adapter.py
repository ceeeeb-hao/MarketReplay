"""Black-box checks of the Linux stdio driver and its example peer."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

cli, adapter, case = sys.argv[1:]
examples = Path(__file__).resolve().parents[1] / "examples"
fifo = examples / "fifo.jsonl"


def run(action, *args, path=fifo, peer=None, rc=0):
    cmd = [cli, action, "--input", path, *args]
    if peer:
        cmd.extend(["--adapter", peer])
    p = subprocess.run(cmd, capture_output=True, timeout=12)
    assert p.returncode == rc, (cmd, p.returncode, p.stderr, p.stdout[:300])
    return p.stderr if rc > 1 else p.stdout


def rows(data):
    return [json.loads(line) for line in data.splitlines()]


# Wrap the real adapter so the fault can occur after it executed a fill but
# before the parent knows whether that fill has taken place.
def proxy(fault):
    script = temp / "worker with spaces"
    script.write_text(f"""#!/usr/bin/env python3
import json, subprocess, sys, time
from pathlib import Path
fault = {fault!r}
marker = Path(__file__).with_suffix(".attempt")
restarted = marker.exists()
if fault == "timeout":
    time.sleep(10)
    sys.exit(1)
with subprocess.Popen([{adapter!r}], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as worker:
    for line in sys.stdin.buffer:
        worker.stdin.write(line)
        worker.stdin.flush()
        response = json.loads(worker.stdout.readline())
        if response["type"] == "ready":
            if fault in ("protocol", "format", "rules"): response[fault] = "999"
            if fault == "reset": response["reset"] = False
            if fault == "durable": response["durable"] = True
            if fault == "mode": response["modes"] = ["trades"]
        else:
            items = response["items"]
            if fault == "wrong-seq": items[0]["seq"] = "0"
            if fault == "missing-lots": del items[0]["view"]["asks"][0]["quantity"]
            if fault == "numeric-id": items[0]["view"]["active_ids"][0] = 40
            if fault == "bad-decimal": items[0]["view"]["receipt"]["remaining"] = "010"
            if fault == "bad-flag": items[0]["view"]["receipt"]["replayed"] = "false"
            if fault == "missing-maker" and items[0]["seq"] == "3":
                del items[0]["view"]["receipt"]["trades"][0]["maker"]
            if fault == "short": items.pop()
            if fault == "ack": response["type"] = "received"
            if fault == "drift" and restarted: items[0]["view"]["asks"] = []
            if fault == "reverse" and items[0]["seq"] == "3":
                items[0]["view"]["asks"].reverse()
            if fault in ("disconnect", "drift", "always") and (not restarted or fault == "always"):
                if items[-1]["seq"] == ("4" if len(items) == 2 else "2"):
                    marker.touch()
                    sys.stdout.buffer.write(b'{{"type":"appl')
                    sys.stdout.buffer.flush()
                    break
        frame = (json.dumps(response) + "\\n").encode()
        if fault == "duplicate":
            frame = frame.replace(b'"type":', b'"type":"bogus","type":')
        if fault == "split":
            for pos in range(0, len(frame), 7):
                sys.stdout.buffer.write(frame[pos:pos+7])
                sys.stdout.buffer.flush()
        else:
            sys.stdout.buffer.write(frame)
            sys.stdout.buffer.flush()
    worker.stdin.close()
""")
    script.chmod(0o700)
    marker = script.with_suffix(".attempt")
    if marker.exists():
        marker.unlink()
    return script


with tempfile.TemporaryDirectory() as directory:
    temp = Path(directory)
    retry = temp / "retry.jsonl"
    subprocess.run([cli, "generate", "--scenario", "retry", "--rounds", "3",
                    "--output", retry], check=True)
    if case == "equivalence":
        empty = temp / "empty.jsonl"
        empty.write_bytes(fifo.read_bytes().splitlines(keepends=True)[0])
        for path in (empty, fifo, examples / "session.jsonl", retry):
            for size in ("1", "4", "64"):
                assert run("replay", "--batch-size", size, peer=adapter, path=path) == run("replay", path=path)
            for mode in ("full", "aggregate", "trades"):
                args = ["--mode", mode]
                report = json.loads(run("compare", *args, "--batch-size", "3", peer=adapter, path=path))
                local = json.loads(run("compare", *args, path=path))
                assert report == dict(local, candidate="external")
        for args in (["--batch-size", "0"], ["--batch-size", "65"], ["--timeout-ms", "0"],
                     ["--candidate", "indexed"]):
            run("compare", *args, peer=adapter, rc=2)
    elif case == "handshake":
        for fault in ("protocol", "format", "rules", "mode", "reset", "durable"):
            assert b"capabilities" in run("compare", peer=proxy(fault), rc=3)
        run("compare", "--mode", "trades", peer=proxy("mode"))
    elif case == "restart":
        for path, size in ((retry, "1"), (fifo, "2")):
            recovered = run("replay", "--batch-size", size, peer=proxy("disconnect"), path=path)
            assert recovered == run("replay", path=path)
            assert (temp / "worker with spaces.attempt").exists()
        assert b"prefix changed" in run("compare", peer=proxy("drift"), rc=3)
        assert b"budget exhausted" in run("compare", peer=proxy("always"), rc=3)
    elif case == "timeout":
        assert b"timeout" in run("compare", "--timeout-ms", "150", peer=proxy("timeout"), rc=3)
    elif case == "frames":
        assert run("replay", peer=proxy("split")) == run("replay")
        for fault in ("wrong-seq", "short", "ack", "duplicate"):
            run("compare", peer=proxy(fault), rc=3)
        for fault in ("missing-lots", "numeric-id", "bad-decimal", "bad-flag", "missing-maker"):
            message = run("compare", peer=proxy(fault), rc=3)
            if b"invalid adapter observation at seq" not in message:
                raise AssertionError(message)
        report = json.loads(run("compare", peer=proxy("reverse"), rc=1))
        assert report["seq"] == "3" and report["difference"]["field"] == "asks[0].order_id"
    elif case == "depth":
        stream = rows(run("feed", "--drop-at", "2", peer=proxy("disconnect")))
        assert [(s["seq"], s["type"]) for s in stream] == [
            ("0", "snapshot"), ("1", "delta"), ("3", "snapshot"), ("4", "delta")]
        assert stream[2]["asks"] == [{"price": "100", "quantity": "14"}]
        assert stream[3]["changes"] == [{"price": "100", "quantity": "8", "side": "sell"}]
        assert rows(run("feed", "--drop-at", "4"))[-1]["asks"] == [{"price": "100", "quantity": "8"}]
        local = run("feed", path=retry)
        assert local == run("feed", "--batch-size", "4", peer=adapter, path=retry)
        assert rows(local)[3]["changes"] == [] and rows(local)[4]["changes"][0]["quantity"] == "0"
    else:
        raise AssertionError(case)
