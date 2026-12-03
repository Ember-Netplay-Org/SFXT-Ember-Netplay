#!/usr/bin/env python3
"""User-space UDP impairment proxy for testing rollback netcode on one machine, without root.

Wiring (both game copies on 127.0.0.1):
  copy A binds port PA and its remote is 127.0.0.1:<a-listen>.
  copy B binds port PB and its remote is 127.0.0.1:<b-listen>.
  --a-target PB  datagrams copy A sends to a-listen are delivered to copy B's bind port PB.
  --b-target PA  datagrams copy B sends to b-listen are delivered to copy A's bind port PA.
A's datagrams leave the proxy from the b-listen socket and B's from a-listen, so each copy sees its remote as the source.

Options take an optional prefix: "--delay 60" sets both directions, "--delay ab:60" (A to B) or "ba:20"
(B to A) one. Delay and jitter are in ms. --outage is START:SECONDS from proxy start and accumulates.
"""
import argparse
import dataclasses
import heapq
import random
import select
import signal
import socket
import sys
import time

DIRS = ("ab", "ba")  # ab: copy A to copy B, ba: copy B to copy A
REORDER_CHANCE = 0.25  # share of datagrams held back when reordering is on


@dataclasses.dataclass
class Impair:
    delay: float = 0.0  # seconds
    jitter: float = 0.0  # seconds, uniform in [delay - jitter, delay + jitter]
    loss_every: int = 0  # drop datagrams number N, 2N, 3N, ... of the direction
    reorder: int = 0  # a held datagram waits for 1..reorder later datagrams
    outages: list = dataclasses.field(default_factory=list)  # (start, length) in seconds from proxy start


@dataclasses.dataclass
class Counts:
    forwarded: int = 0
    dropped: int = 0
    reordered: int = 0
    queued: int = 0
    max_queue: int = 0


@dataclasses.dataclass
class Config:
    a_listen: int
    a_target: tuple
    b_listen: int
    b_target: tuple
    impairs: dict = dataclasses.field(default_factory=lambda: {d: Impair() for d in DIRS})
    seed: int = 1
    duration: float = None  # seconds; None runs until interrupted


def parse_target(text):
    host, sep, port = text.rpartition(":")
    if not sep or not host or not port.isdigit():
        raise argparse.ArgumentTypeError(f"HOST:PORT expected, got {text!r}")
    return host, int(port)


def split_direction(raw):
    """'ab:60' -> (('ab',), '60'); '60' -> (both directions, '60')."""
    head, sep, rest = raw.partition(":")
    if sep and head in DIRS:
        return (head,), rest
    return DIRS, raw


def milliseconds(text):
    return float(text) / 1000


def build_impairs(args):
    impairs = {d: Impair() for d in DIRS}
    scalars = (("delay", args.delay, milliseconds), ("jitter", args.jitter, milliseconds),
               ("loss_every", args.loss_every, int), ("reorder", args.reorder, int))
    for name, raws, convert in scalars:
        for raw in raws:
            dirs, text = split_direction(raw)
            for d in dirs:
                setattr(impairs[d], name, convert(text))
    for raw in args.outage:
        dirs, text = split_direction(raw)
        start, length = (float(x) for x in text.split(":"))
        for d in dirs:
            impairs[d].outages.append((start, length))
    for imp in impairs.values():
        if imp.delay < 0 or imp.jitter < 0 or imp.loss_every < 0 or imp.reorder < 0:
            raise ValueError("impairment values must not be negative")
    return impairs


class Proxy:
    """The impairment model: datagrams in with their arrival time, a time-ordered schedule out. No sockets."""

    def __init__(self, impairs, seed, start=0.0):
        self.impairs = impairs
        self.rng = random.Random(seed)
        self.start = start
        self.heap = []  # (due, seq, direction, data)
        self.seq = 0
        self.count = {d: 0 for d in DIRS}
        self.holds = {d: [] for d in DIRS}  # [datagrams still to wait for, data]
        self.stats = {d: Counts() for d in DIRS}

    def arrive(self, d, data, now):
        imp, st = self.impairs[d], self.stats[d]
        self.count[d] += 1
        if self._drops(d, now):
            st.dropped += 1
            return
        due = now + self._latency(imp)
        ready = [old for remaining, old in self.holds[d] if remaining <= 1]
        self.holds[d] = [[remaining - 1, old] for remaining, old in self.holds[d] if remaining > 1]
        hold_for = self._hold_for(imp)
        if hold_for:
            self.holds[d].append([hold_for, data])
        else:
            self._push(d, due, data)
        for old in ready:  # released right after this datagram: it overtook the ones it waited for
            self.stats[d].reordered += 1
            self._push(d, due, old)

    def pump(self, now, send):
        """Sends every datagram due by now through send(direction, data); a send that raises OSError is a drop."""
        while self.heap and self.heap[0][0] <= now:
            _, _, d, data = heapq.heappop(self.heap)
            st = self.stats[d]
            st.queued -= 1
            try:
                send(d, data)
            except OSError:
                st.dropped += 1
            else:
                st.forwarded += 1

    def next_due(self):
        return self.heap[0][0] if self.heap else None

    def finish(self):
        """Datagrams still held or queued at exit count as dropped."""
        for d in DIRS:
            st = self.stats[d]
            st.dropped += len(self.holds[d]) + st.queued
            st.queued = 0
            self.holds[d] = []
        self.heap = []

    def _push(self, d, due, data):
        self.seq += 1
        heapq.heappush(self.heap, (due, self.seq, d, data))
        st = self.stats[d]
        st.queued += 1
        st.max_queue = max(st.max_queue, st.queued)

    def _drops(self, d, now):
        imp = self.impairs[d]
        t = now - self.start
        if any(s <= t < s + length for s, length in imp.outages):
            return True
        return imp.loss_every > 0 and self.count[d] % imp.loss_every == 0

    def _latency(self, imp):
        if imp.jitter <= 0:
            return imp.delay
        return max(0.0, imp.delay + self.rng.uniform(-imp.jitter, imp.jitter))

    def _hold_for(self, imp):
        if imp.reorder <= 0 or self.rng.random() >= REORDER_CHANCE:
            return 0
        return self.rng.randint(1, imp.reorder)


def bind(port):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", port))
    return s


def run(cfg):
    """Runs the proxy until cfg.duration is over or it is interrupted. Returns the Proxy, whose stats are the summary."""
    t0 = time.monotonic()
    proxy = Proxy(cfg.impairs, cfg.seed, t0)
    end = None if cfg.duration is None else t0 + cfg.duration
    a, b = bind(cfg.a_listen), bind(cfg.b_listen)
    send = {"ab": b, "ba": a}  # A to B leaves from B's remote port, B to A from A's
    target = {"ab": cfg.a_target, "ba": cfg.b_target}
    try:
        while end is None or time.monotonic() < end:
            now = time.monotonic()
            wake = [t for t in (proxy.next_due(), end) if t is not None]
            timeout = max(0.0, min(wake) - now) if wake else None  # None blocks until a datagram arrives
            ready, _, _ = select.select([a, b], [], [], timeout)
            now = time.monotonic()
            for s in ready:
                try:
                    data, _ = s.recvfrom(65535)
                except OSError:
                    continue  # Windows reports an ICMP refusal from an earlier send here
                proxy.arrive("ab" if s is a else "ba", data, now)
            proxy.pump(now, lambda d, data: send[d].sendto(data, target[d]))
    except KeyboardInterrupt:
        pass
    finally:
        a.close()
        b.close()
    proxy.finish()
    return proxy


def main(argv=None):
    p = argparse.ArgumentParser(description="User-space UDP impairment proxy between two loopback game copies.")
    p.add_argument("--a-listen", type=int, required=True, metavar="PORT", help="copy A's remote (A sends here)")
    p.add_argument("--a-target", type=parse_target, required=True, metavar="HOST:PORT", help="copy B's bind port")
    p.add_argument("--b-listen", type=int, required=True, metavar="PORT", help="copy B's remote (B sends here)")
    p.add_argument("--b-target", type=parse_target, required=True, metavar="HOST:PORT", help="copy A's bind port")
    p.add_argument("--delay", action="append", default=[], metavar="[ab:|ba:]MS", help="fixed one-way delay")
    p.add_argument("--jitter", action="append", default=[], metavar="[ab:|ba:]MS", help="uniform +- jitter")
    p.add_argument("--loss-every", action="append", default=[], metavar="[ab:|ba:]N", help="drop every Nth datagram")
    p.add_argument("--reorder", action="append", default=[], metavar="[ab:|ba:]WINDOW", help="hold back up to WINDOW")
    p.add_argument("--outage", action="append", default=[], metavar="[ab:|ba:]START:SECONDS", help="drop all for a time")
    p.add_argument("--seed", type=int, default=1, help="seed for jitter and reorder (default 1)")
    p.add_argument("--duration", type=float, default=None, metavar="SECONDS", help="exit after this long")
    args = p.parse_args(argv)
    try:
        impairs = build_impairs(args)
    except ValueError as e:
        p.error(str(e))
    for sig in (signal.SIGINT, signal.SIGTERM):  # a background job may inherit SIGINT as ignored
        signal.signal(sig, signal.default_int_handler)
    cfg = Config(args.a_listen, args.a_target, args.b_listen, args.b_target, impairs, args.seed, args.duration)
    print(f"udp_impair: A remote {cfg.a_listen}, A to port {cfg.a_target[1]}; B remote {cfg.b_listen}, "
          f"B to port {cfg.b_target[1]}", file=sys.stderr)
    try:
        proxy = run(cfg)
    except OSError as e:
        print(f"udp_impair: {e}", file=sys.stderr)
        return 1
    for d in DIRS:
        s = proxy.stats[d]
        print(f"{d}: forwarded {s.forwarded} dropped {s.dropped} reordered {s.reordered} max queue {s.max_queue}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
