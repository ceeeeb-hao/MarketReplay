"""Map the pinned native observations into six independent order-events/1 cases."""
import argparse
from decimal import Decimal
import json
from pathlib import Path

RECORD = Path(__file__).resolve().parents[1] / "history/nautilus5429/recorded.json"


def units(raw):
    value = Decimal(raw) * 10000
    if value != int(value):
        raise ValueError("quantity exceeds witness precision")
    return str(int(value))


def published(out):
    row = dict(seq=str(out["seq"]), venue_ns=str(out["venue_ns"]))
    if out["kind"] == "OrderFilled":
        return dict(row, kind="trade", trade_id=out["trade"], qty=units(out["qty"]))
    if out["kind"] == "OrderCanceled":
        return dict(row, kind="terminal")
    raise ValueError(out["kind"])


def write_case(path, manifest, events, schedule):
    (path / "case.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf8")
    for name, rows in (("events", events), ("schedule", schedule)):
        (path / (name + ".jsonl")).write_text(
            "".join(json.dumps(row) + "\n" for row in rows), encoding="utf8")


def convert(root):
    record = json.loads(RECORD.read_text(encoding="utf8"))
    for version in ("parent", "fixed"):
        commit = record["versions"][version]["commit"]
        for case in ("terminal_first", "fill_first", "zero_fill"):
            run = f"5429-{version}-{case}"
            # Local witness aliases. No claim about a production account or session.
            order = dict(venue="lighter", account="fixture", session=run, order_id="ioc", generation="1")
            manifest = dict(schema="order-events/1", run_id=run, order_key=order,
                            origin=f"NautilusTrader#5429@{commit}", unit="0.0001", clock="frame",
                            mode="recorded", consumer="recorded/1", initial={}, checks=["Q3"],
                            contract="ioc-details-before-terminal/1")
            events, schedule = [], []
            for row in record["traces"][version]:
                if row["case"] != case:
                    continue
                step = str(row["step"])
                frame = row["input"]
                event = dict(event_id="frame-" + step, run_id=run, order_key=order,
                             source="dispatch", source_seq=step, kind=frame["kind"],
                             venue_ns=str(frame["venue_ms"] * 1_000_000))
                if frame["kind"] == "trade":
                    event.update(trade_id=str(frame["id"]), qty=units(frame["qty"]))
                elif frame["kind"] == "terminal":
                    event.update(cumulative=units(frame["filled"]))
                else:
                    raise ValueError(frame["kind"])
                if "published" in row:
                    event["published"] = [published(output) for output in row["published"]]
                events.append(event)
                schedule.append(dict(event_id=event["event_id"], at=step, tie="0"))
            path = root / version / case
            path.mkdir(parents=True)
            write_case(path, manifest, events, schedule)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("new_directory", type=Path)
    args = parser.parse_args()
    args.new_directory.mkdir(parents=True)
    convert(args.new_directory)
