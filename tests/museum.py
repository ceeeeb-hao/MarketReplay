"""Black-box checks of the installed-style museum interface from an empty directory."""
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

CLI, DEMO = [Path(x).resolve() for x in sys.argv[1:]]
ROOT = Path(__file__).resolve().parents[1]
INDEX = ROOT / "examples/museum/catalog.json"


def read(path):
    return json.loads(path.read_text(encoding="utf8"))


def museum(*args, code=0, binary=CLI, empty_path=False):
    env = dict(os.environ)
    if empty_path:
        env["PATH"] = ""
    p = subprocess.run([binary, "museum", *args], env=env, capture_output=True, timeout=30)
    assert p.returncode == code, (args, p.returncode, p.stderr, p.stdout)
    if code >= 2:
        assert not p.stdout and p.stderr
        return p.stderr.decode()
    return p.stdout.decode()


def verify(case, out, *options, **kwargs):
    result = json.loads(museum("verify", case, "--dir", out, *options, **kwargs))
    assert result == read(Path(out) / "result.json")
    md = (Path(out) / "summary.md").read_text(encoding="utf8")
    assert case in md and "本次验证" in md and "案例预期" in md
    if case.startswith("H"):
        assert "本次未执行" in md and result["fixed"] in md
    assert result["schema"] == "museum-result/1" and result["id"] == case
    assert read(Path(out) / "case.json")["case"] == read(INDEX)["cases"][case]
    return result


def browse():
    data = json.loads(museum("list", "--json", empty_path=True))
    assert data == read(INDEX)
    assert list(data["cases"]) == ["H001", "H002", "S001", "S002"]
    for key, entry in data["cases"].items():
        assert key in museum("list")
        assert entry["title"] in museum("show", key)
        assert json.loads(museum("show", key, "--json")) == {"id": key, "case": entry}
        assert all(entry[k] for k in ("contract", "control", "first_difference", "impact", "limit",
                                      "source", "input", "cost", "attribution", "license"))
    for args in ((), ("list", "--dir", "bad"), ("show", "../H001"), ("show", "H001", "--native", "."),
                 ("verify", "H001"), ("verify", "S001", "--dir", "bad", "--native", "."),
                 ("verify", "S002", "--dir", "bad", "--dir", "other")):
        museum(*args, code=2)
    assert not list(Path.cwd().iterdir())


def history():
    for key in ("H001", "H002"):
        result = verify(key, key, "--catalog", INDEX, empty_path=True)
        assert result["archive"] == "passed" and result["native"] == "not_run"
        assert result["replay"] == "not_applicable"
        assert not (Path(key) / "runner").exists()
        for role in ("fixed", "parent"):
            data = read(INDEX)
            data["cases"][key][role] = "a" * 40
            Path("changed.json").write_text(json.dumps(data))
            err = museum("verify", key, "--dir", "bad", "--catalog", "changed.json", code=2)
            assert "catalog" in err and not Path("bad").exists()
        # A supplied catalog is strictly data. No hooks or unknown properties.
        data = read(INDEX)
        data["cases"][key]["command"] = "unexpected"
        Path("changed.json").write_text(json.dumps(data))
        museum("verify", key, "--dir", "bad", "--catalog", "changed.json", code=2)
        museum("verify", key, "--dir", key, code=2)
        assert result == read(Path(key) / "result.json")

        missing = verify(key, key + "-skip", "--native", "missing source", code=1)
        assert missing["archive"] == "passed" and missing["native"] == "not_run"
        assert "reason" in missing

    # Nothing from the supplied path may be interpreted as command syntax.
    folder = Path("clone ; touch injected")
    (folder / ".git").mkdir(parents=True)
    skipped = verify("H001", "missing-tools", "--native", folder, empty_path=True, code=1)
    assert skipped["native"] == "not_run" and not Path("injected").exists()
    capture = read(Path("H002/recorded.json"))
    for tag in ("parent", "fixed"):
        assert capture["versions"][tag]["commit"] == read(INDEX)["cases"]["H002"][tag]
    assert capture["traces"]["fixed"][0]["published"] == []
    assert (Path("H001/recorded.txt").read_bytes() ==
            (ROOT / "examples/museum/liquibook32.txt").read_text().encode())


def synthetic():
    normal = verify("S001", "control", empty_path=True)
    assert normal["indexed"] == "passed" and normal["teaching"] == "not_run"
    assert not Path("control/faulty-fifo").exists()
    demo = verify("S001", "demo", binary=DEMO)
    assert demo["indexed"] == demo["teaching"] == "passed"
    for candidate, maker in (("indexed", "40"), ("faulty-fifo", "30")):
        report = read(Path("demo") / candidate / "summary.json")
        assert report["original"]["summary"]["first_fill_difference"] is None
        assert report["experiment"]["observed"]["candidate"][0]["maker"] == maker

    decision = verify("S002", "two waits", empty_path=True)
    assert decision["excess_at_tie"] == {"fill_first": "0", "terminal_first": "4"}
    out = Path("two waits")
    assert (out / decision["review"]).is_file()
    cases = read(out / "review/report.json")["cases"]
    for name, case in zip(("B", "C"), cases):
        v = case["baseline"]
        assert v["control"] == read(out / name / "guarded.json")
        assert (v["primary"]["intended"], v["control"]["intended"]) == ("10", "6")
        assert v["rows"][1]["timing"]["pattern"] == ("late_arrival" if name == "B" else "ready_queue")


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    with TemporaryDirectory() as tmp:
        start = Path.cwd()
        try:
            os.chdir(tmp)
            for test in (browse, history, synthetic):
                test()
                print("PASS", test.__name__)
        finally:
            os.chdir(start)
