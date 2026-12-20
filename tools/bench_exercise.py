#!/usr/bin/env python3
"""Live bench exercise for the v0.4.0 native host protocol.

Usage:
    python3 tools/bench_exercise.py /dev/ttyACM0 [--baud 57600]

Exercises identity rules, link state and snapshot ordering, key-only and
Everyone addresses, size refusal, a 512-byte datagram, queue filling,
congestion, cancel by tag and address, close ordering and the
one-outcome-per-accepted-datagram invariant. It keys PTT and transmits on
the attached TNC, so connect a dummy load or bench radio first.
"""
from __future__ import annotations

import argparse
import pathlib
import sys
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import ninotnc_host as h  # noqa: E402


def run(port: str, baud: int) -> int:
    transport = h.SerialTransport(port, baud)
    session = h.HostSession(transport, client_name="bench_exercise")
    events: list[object] = []
    session.subscribe(events.append)
    try:
        ack = session.handshake(timeout=3.0)
        print("INFO", ack.modem_name, ack.fw_version, hex(ack.capabilities.raw))

        r = session.set_identity("M0LTE")
        print("IDENTITY same", r.result_name)
        if r.result != 0:
            return 1
        r = session.set_identity("M0ABC")
        assert r.result == 2, r
        print("IDENTITY different", r.result_name)

        snap = session.snapshot()
        assert len(snap.entries) == 0, snap
        print("SNAPSHOT empty ok")

        bob = h.LinkAddress.from_ascii("G9XYZ")
        carol = h.LinkAddress.from_ascii("M0ABC")
        me = h.LinkAddress.from_ascii("M0LTE")
        frame = h.build_ax25_ui_frame("CQ", 0, "HELLO", 0, b"bench test")

        r = session.send(frame, bob, me, tag=0x101)
        assert r.result == 0, r
        time.sleep(0.05)
        session.pump(0.5)
        r = session.send(frame, bob, me, tag=0x102)
        assert r.result == 0, r
        session.wait_for(h.Transmitted, lambda e: e.tag == 0x102, timeout=5)
        snap = session.snapshot()
        assert len(snap.entries) == 1 and snap.entries[0].address == bob, snap
        print("LINK_STATE/SNAPSHOT Bob ok", snap.entries[0].rate_bps,
              snap.entries[0].format, snap.entries[0].datagram_room,
              snap.entries[0].knowledge_name)

        r = session.send(frame, h.LinkAddress.from_key(bob.key), me, tag=0x103)
        assert r.result == 0, r
        tr = session.wait_for(h.Transmitted, lambda e: e.tag == 0x103, timeout=5)
        assert tr.to == bob, tr
        print("KEY-ONLY send maps to Bob, transmitted address", tr.to)

        r = session.send(frame, h.LinkAddress.everyone(), me, tag=0x104)
        assert r.result == 0, r
        tr = session.wait_for(h.Transmitted, lambda e: e.tag == 0x104, timeout=5)
        assert tr.to.is_everyone
        snap = session.snapshot()
        assert len(snap.entries) == 1
        print("EVERYONE send ok, snapshot still", len(snap.entries), "entry")

        r = session.send(bytes(513), bob, me, tag=0x105)
        assert r.result == 1, r
        print("TOO LARGE result", r.result_name)

        big = bytes([0x41 + (i % 26) for i in range(512)])
        r = session.send(big, carol, me, tag=0x201)
        assert r.result == 0, r
        print("BIG send accepted, airtime about 4.3 s; filling queue")
        accepted = [0x101, 0x102, 0x103, 0x104, 0x201]
        refused = []
        for tag, dest in ((0x202, bob), (0x203, bob), (0x204, h.EVERYONE),
                          (0x205, carol), (0x206, carol)):
            r = session.send(frame, dest, me, tag=tag)
            if r.result == 0:
                accepted.append(tag)
            else:
                refused.append(tag)
            print(f"  send tag 0x{tag:x} -> {r.result_name}")
        assert refused == [0x206], refused
        session.pump(0.05)
        to_dropped = [e for e in events if isinstance(e, h.Dropped)]
        to_cong = [e for e in events if isinstance(e, h.Congestion)]
        to_link = [e for e in events if isinstance(e, h.LinkState)]
        print("events so far: link_state", len(to_link), "congestion",
              [(str(c.address), c.writable) for c in to_cong],
              "dropped", len(to_dropped))

        r = session.cancel_tag(0x202)
        print("CANCEL_TAG 0x202 count", r.count)
        assert r.count == 1
        session.pump(0.1)
        dropped = [e for e in events if isinstance(e, h.Dropped)]
        print("DROPPED events", [(hex(d.tag), d.reason_name) for d in dropped])
        assert any(d.tag == 0x202 and d.reason == 0 for d in dropped), dropped

        r = session.cancel_address(bob)
        print("CANCEL_ADDRESS Bob count", r.count)
        assert r.count == 1

        snap = session.snapshot()
        print("SNAPSHOT addresses",
              [str(e.address) for e in snap.entries])

        session.close_session(timeout=12.0, wait_closed=True)
        print("CLOSED received", session.closed)
        closed_idx = next(i for i, e in enumerate(events)
                          if isinstance(e, h.Closed))
        after = events[closed_idx + 1:]
        print("events after CLOSED", len(after))
        trans = [e for e in events if isinstance(e, h.Transmitted)]
        drops = [e for e in events if isinstance(e, h.Dropped)]
        print("summary: transmitted", len(trans), "dropped", len(drops),
              "dropped reasons", sorted(set(d.reason_name for d in drops)))
        assert not after
        for tag in accepted:
            n = sum(1 for e in trans if e.tag == tag) + \
                sum(1 for e in drops if e.tag == tag)
            assert n == 1, (hex(tag), n)
        for tag in refused:
            n = sum(1 for e in trans if e.tag == tag) + \
                sum(1 for e in drops if e.tag == tag)
            assert n == 0, (hex(tag), n)
        print("accepted datagram outcome invariant ok")
        return 0
    finally:
        session.disconnect()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", nargs="?", default="/dev/ttyACM0",
                        help="serial port (default /dev/ttyACM0)")
    parser.add_argument("--baud", type=int, default=57600)
    args = parser.parse_args(argv)
    return run(args.port, args.baud)


if __name__ == "__main__":
    raise SystemExit(main())
