"""Statistics for one open-loop trace and matched pairs on the same host."""
from math import ceil
from statistics import median


def distribution(values):
    ordered = sorted(values)
    n = len(ordered)
    return dict(n=n, p50=ordered[(n - 1) // 2] if n else None,
                p99=ordered[n - 1 - n // 100] if n else None,
                mean=round(sum(ordered) / n, 2) if n else None)


def describe(rows, meta, config, timeout_us):
    # All times are nanoseconds from a common epoch. A missing milestone
    # censors that stage only. Never impute a fast completion for a lost ack.
    n = len(rows)
    if n != sum(p["count"] for p in config["phases"]):
        raise ValueError("missing sample")
    capacity = config["capacity"]
    cutoff = meta["cutoff_ns"]
    sent = started = finished = acked = rejected = trades = late = peak = 0
    previous = [-1] * 5
    for i, (seq, plan, entry, start, end, ack, fills, reject) in enumerate(rows):
        times = [plan, entry, start, end, ack]
        seen = [t for t in times if t >= 0]
        if (seq != i + 1 or plan < 0 or plan >= meta["duration_ns"] or
                times != sorted(seen) + [-1] * (5 - len(seen)) or seen[-1] > cutoff or
                any(t >= 0 and (last > t or (i and last < 0)) for last, t in zip(previous, times))):
            raise ValueError("invalid sequence or timestamps")
        previous = times
        sent += entry >= 0
        started += start >= 0
        finished += end >= 0
        late += (ack if ack >= 0 else cutoff) - plan > timeout_us * 1000
        if entry >= 0:
            while acked < i and 0 <= rows[acked][5] <= entry:
                acked += 1
            peak = max(peak, i + 1 - acked)
        if ack >= 0:
            trades += fills
            rejected += reject
    if peak > capacity:
        raise ValueError("in-flight capacity exceeded")
    acked = sum(r[5] >= 0 for r in rows)
    elapsed = max(meta["duration_ns"], rows[-1][5]) if acked == n else cutoff
    counts = dict(input=n, admitted=sent, finished=finished, completed=acked, rejected=rejected,
                  trades=trades, timed_out=late, unfinished=n - acked, unsent=n - sent,
                  queued=sent - started, in_service=started - finished, unconfirmed=finished - acked)

    def latency(part):
        return {key: distribution(r[b] - r[a] for r in part if r[b] >= 0)
                for key, a, b in (("send_lag", 1, 2), ("queue", 2, 3), ("service", 3, 4),
                                  ("ack_lag", 4, 5), ("end_to_end", 1, 5))}

    # Backpressure belongs to the outstanding window. Only count additional
    # sender delay once both a slot and the next planned command are ready.
    sender = distribution(
        r[2] - max(r[1], rows[i-1][2] if i else 0, rows[i-capacity][5] if i >= capacity else 0)
        for i, r in enumerate(rows) if r[2] >= 0)
    phases = []
    offset = boundary = 0
    for p in config["phases"]:
        stop = offset + p["count"]
        boundary += p["count"] * 1_000_000_000 // p["rate"]
        # Phase percentiles group by planned arrival. Backlog is measured at
        # the wall-clock boundary and therefore includes earlier phases.
        pending = sum(r[5] < 0 or r[5] >= boundary for r in rows[:stop])
        unsent = sum(r[2] < 0 or r[2] >= boundary for r in rows[:stop])
        phases.append(dict(**p, end_ns=boundary, pending_at_end=pending,
                           unsent_at_end=unsent, latency_ns=latency(rows[offset:stop])))
        offset = stop
    if boundary != meta["duration_ns"]:
        raise ValueError("schedule duration mismatch")
    return dict(counts=counts, elapsed_ns=elapsed, peak_outstanding=peak,
                commands_s=1e9 * acked / elapsed, trades_s=1e9 * trades / elapsed,
                latency_ns=latency(rows), sender_extra_ns=sender, phases=phases)


def compare(controls, pairs, floor):
    """A/A calibration is disjoint from the candidate pairs, including A/A holdouts."""
    if len(controls) < 3 or len(pairs) < 3:
        raise ValueError("at least three calibration and comparison pairs required")
    all_runs = [run for pair in controls + pairs for run in pair]
    if any(run["counts"]["unfinished"] for run in all_runs):
        return {"verdict": "incomplete", "suspect": "insufficient_evidence"}
    if len({tuple(run["counts"][k] for k in ("input", "rejected", "trades"))
            for run in all_runs}) != 1:
        raise ValueError("different business outcomes")
    metrics = {"throughput": lambda x: x["commands_s"],
               "p99": lambda x: x["latency_ns"]["end_to_end"]["p99"],
               "service": lambda x: x["latency_ns"]["service"]["mean"],
               "sender": lambda x: x["sender_extra_ns"]["mean"]}
    result = {}
    for key, value in metrics.items():
        def change(a, b):
            return 100 * (value(b) - value(a)) / max(value(a), 1)
        noise = sorted(abs(change(a, b)) for a, b in controls)
        limit = max(floor, noise[ceil(.9 * len(noise)) - 1])
        deltas = [change(a, b) for a, b in pairs]
        direction = -1 if key == "throughput" else 1
        hits = sum(direction * x > limit for x in deltas)
        result[key] = dict(median_change_pct=median(deltas), threshold_pct=limit, hits=hits,
                           alarm=hits * 3 >= len(pairs) * 2)
    suspect = "insufficient_evidence"
    alarm = result["throughput"]["alarm"] or result["p99"]["alarm"]
    worker, sender = result["service"]["alarm"], result["sender"]["alarm"]
    if alarm and worker != sender:
        suspect = "engine" if worker else "sender"
    timeout_delta = median(b["counts"]["timed_out"] - a["counts"]["timed_out"] for a, b in pairs)
    return dict(verdict="regression" if alarm else "no_alarm", suspect=suspect, metrics=result,
                median_timeout_delta=timeout_delta, pairs=len(pairs))
