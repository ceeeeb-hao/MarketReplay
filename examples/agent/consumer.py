#!/usr/bin/python3
"""Offline IOC consumer. No market connection, file input or trading API."""

import json
import sys


class Order:
    def __init__(self, target, fault):
        self.target = int(target)
        self.fault = fault
        self.fills = {}
        self.declared = None
        self.pending = False
        self.closed = False

    def deliver(self, event):
        actions = []
        kind = event["kind"]
        if kind == "context":
            return actions
        if kind == "trade":
            trade = event["trade_id"]
            if trade not in self.fills or self.fault == "retry":
                self.fills[trade] = int(event["qty"])
                actions.append(event)
        elif kind == "terminal" and not (self.closed or self.pending):
            self.pending = True
            self.declared = event.get("cumulative")

        if not self.pending:
            return actions
        known = sum(self.fills.values())
        if kind == "timeout":
            actions.append({"kind": "reconcile"})
        elif self.declared == str(known) or self.fault == "early":
            actions.append({"kind": "terminal"})
            if known < self.target:
                actions.append({"kind": "intent", "qty": str(self.target - known)})
        else:
            return actions
        self.pending, self.closed = False, True
        return actions


def serve(fault=None, reset=True):
    for line in sys.stdin:
        reply = json.loads(line)
        op = reply["op"]
        if op == "hello":
            assert reply["protocol"] == "order-peer/1" and reply["mode"] == "fixed"
            reply["reset"] = reset
        if op in ("hello", "reset"):
            order = Order(reply["target"], fault)
        elif op == "deliver":
            actions = order.deliver(reply.pop("event"))
        elif op == "observe":
            reply.update(actions=actions, complete=True)
            actions = None
        elif op != "finish":
            raise ValueError("unexpected operation")
        print(json.dumps(reply), flush=True)
        if op == "finish":
            return


if __name__ == "__main__":
    serve()
