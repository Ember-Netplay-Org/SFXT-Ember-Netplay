"""Self-tests for udp_impair.py: the impairment model without sockets, then the real proxy on loopback."""
import argparse
import os
import socket
import subprocess
import sys
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import udp_impair as up  # noqa: E402


def impairs(ab=None, ba=None):
    return {"ab": up.Impair(**(ab or {})), "ba": up.Impair(**(ba or {}))}


def run_model(proxy, arrivals, horizon=100.0):
    """arrivals: [(direction, time)], datagram i carries payload str(i). Returns [(direction, i)] in send order."""
    for i, (d, now) in enumerate(arrivals):
        proxy.arrive(d, str(i).encode(), now)
    out = []
    proxy.pump(horizon, lambda d, data: out.append((d, int(data))))
    return out


def free_port():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


class ModelTests(unittest.TestCase):
    def test_fixed_delay_holds_until_due(self):
        p = up.Proxy(impairs(ab={"delay": 0.2}), seed=1)
        p.arrive("ab", b"x", 1.0)
        self.assertEqual(run_model_none(p, 1.19), [])
        self.assertAlmostEqual(p.next_due(), 1.2)
        self.assertEqual(run_model_none(p, 1.2), ["ab"])

    def test_jitter_stays_within_bounds(self):
        p = up.Proxy(impairs(ab={"delay": 0.09, "jitter": 0.015}), seed=3)
        for _ in range(500):
            p.arrive("ab", b"x", 0.0)
        dues = [item[0] for item in p.heap]
        self.assertTrue(all(0.075 - 1e-9 <= t <= 0.105 + 1e-9 for t in dues))
        self.assertGreater(len(set(dues)), 400)

    def test_loss_every_drops_the_nth_datagram(self):
        p = up.Proxy(impairs(ab={"loss_every": 3}), seed=1)
        out = run_model(p, [("ab", 0.0)] * 9)
        self.assertEqual([i for _, i in out], [0, 1, 3, 4, 6, 7])
        self.assertEqual(p.stats["ab"].dropped, 3)

    def test_outage_drops_only_inside_its_window(self):
        p = up.Proxy(impairs(ab={"outages": [(1.0, 0.5)]}), seed=1, start=0.0)
        out = run_model(p, [("ab", 0.9), ("ab", 1.0), ("ab", 1.49), ("ab", 1.5)])
        self.assertEqual(out, [("ab", 0), ("ab", 3)])

    def test_outage_is_per_direction(self):
        p = up.Proxy(impairs(ab={"outages": [(0.0, 5.0)]}), seed=1)
        out = run_model(p, [("ab", 1.0), ("ba", 1.0)])
        self.assertEqual(out, [("ba", 1)])

    def test_reorder_changes_the_order_and_conserves_datagrams(self):
        p = up.Proxy(impairs(ab={"reorder": 3}), seed=5)
        out = run_model(p, [("ab", i * 0.001) for i in range(300)], horizon=1000.0)
        indices = [i for _, i in out]
        self.assertNotEqual(indices, sorted(indices))
        self.assertGreater(p.stats["ab"].reordered, 0)
        held = sum(len(h) for h in p.holds.values())
        self.assertEqual(len(indices) + held, 300)

    def test_same_seed_repeats_the_same_sequence(self):
        def sequence(seed):
            p = up.Proxy(impairs(ab={"jitter": 0.01, "reorder": 4, "loss_every": 7}), seed=seed)
            return run_model(p, [("ab", i * 0.002) for i in range(400)], horizon=1000.0)

        self.assertEqual(sequence(7), sequence(7))
        self.assertNotEqual(sequence(7), sequence(8))

    def test_finish_counts_leftovers_as_dropped(self):
        p = up.Proxy(impairs(ab={"reorder": 3, "delay": 0.5}), seed=2)
        out = run_model(p, [("ab", i * 0.01) for i in range(200)], horizon=1.0)
        self.assertTrue(0 < len(out) < 200)
        p.finish()
        self.assertEqual(p.stats["ab"].forwarded, len(out))
        self.assertEqual(p.stats["ab"].forwarded + p.stats["ab"].dropped, 200)

    def test_max_queue_tracks_depth(self):
        p = up.Proxy(impairs(ab={"delay": 1.0}), seed=1)
        run_model(p, [("ab", 0.0)] * 5, horizon=0.5)
        self.assertEqual(p.stats["ab"].max_queue, 5)

    def test_build_impairs_reads_direction_prefixes(self):
        args = argparse.Namespace(delay=["ab:60"], jitter=["15"], loss_every=["ba:4"], reorder=[],
                                  outage=["ba:1.5:2"])
        imp = up.build_impairs(args)
        self.assertAlmostEqual(imp["ab"].delay, 0.06)
        self.assertAlmostEqual(imp["ba"].delay, 0.0)
        self.assertAlmostEqual(imp["ab"].jitter, 0.015)
        self.assertAlmostEqual(imp["ba"].jitter, 0.015)
        self.assertEqual((imp["ab"].loss_every, imp["ba"].loss_every), (0, 4))
        self.assertEqual(imp["ab"].outages, [])
        self.assertEqual(imp["ba"].outages, [(1.5, 2.0)])

    def test_build_impairs_rejects_negative_values(self):
        args = argparse.Namespace(delay=["-5"], jitter=[], loss_every=[], reorder=[], outage=[])
        with self.assertRaises(ValueError):
            up.build_impairs(args)


def run_model_none(proxy, now):
    """Sends everything due by now; returns the directions that left, one entry per datagram."""
    out = []
    proxy.pump(now, lambda d, data: out.append(d))
    return out


class LoopbackTests(unittest.TestCase):
    """Two copies on loopback, the proxy in a thread. Copy A binds pa, copy B binds pb."""

    def setUp(self):
        self.la, self.lb, self.pa, self.pb = free_port(), free_port(), free_port(), free_port()
        self.copy_a = self.bind_copy(self.pa)
        self.copy_b = self.bind_copy(self.pb)

    def tearDown(self):
        self.copy_a.close()
        self.copy_b.close()

    @staticmethod
    def bind_copy(port):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind(("127.0.0.1", port))
        s.settimeout(5)
        return s

    def start_proxy(self, duration, **imp):
        cfg = up.Config(a_listen=self.la, a_target=("127.0.0.1", self.pb), b_listen=self.lb,
                        b_target=("127.0.0.1", self.pa), impairs=impairs(**imp), seed=1, duration=duration)
        thread = threading.Thread(target=up.run, args=(cfg,))
        thread.start()
        time.sleep(0.3)  # let the proxy bind its two ports before the copies send
        return thread

    def test_wiring_delivers_both_ways_from_the_expected_ports(self):
        thread = self.start_proxy(duration=1.5)
        self.copy_a.sendto(b"from-a", ("127.0.0.1", self.la))
        data, src = self.copy_b.recvfrom(2048)
        self.assertEqual((data, src[1]), (b"from-a", self.lb))
        self.copy_b.sendto(b"from-b", ("127.0.0.1", self.lb))
        data, src = self.copy_a.recvfrom(2048)
        self.assertEqual((data, src[1]), (b"from-b", self.la))
        thread.join(10)
        self.assertFalse(thread.is_alive())

    def test_delay_is_applied_within_tolerance(self):
        thread = self.start_proxy(duration=2.0, ab={"delay": 0.2})
        t0 = time.monotonic()
        self.copy_a.sendto(b"x", ("127.0.0.1", self.la))
        self.copy_b.recvfrom(2048)
        elapsed = time.monotonic() - t0
        thread.join(10)
        self.assertTrue(0.18 <= elapsed < 0.6, f"elapsed {elapsed:.3f}")


class CommandLineTests(unittest.TestCase):
    script = os.path.join(HERE, "udp_impair.py")

    def test_runs_for_duration_and_prints_one_line_per_direction(self):
        ports = [str(free_port()) for _ in range(4)]
        r = subprocess.run([sys.executable, "-I", self.script, "--a-listen", ports[0],
                            "--a-target", f"127.0.0.1:{ports[1]}", "--b-listen", ports[2],
                            "--b-target", f"127.0.0.1:{ports[3]}", "--duration", "0.3"],
                           capture_output=True, text=True, timeout=30)
        self.assertEqual(r.returncode, 0, r.stderr)
        lines = r.stdout.strip().splitlines()
        self.assertEqual([line.split(":")[0] for line in lines], ["ab", "ba"])
        self.assertIn("forwarded 0 dropped 0 reordered 0 max queue 0", lines[0])

    def test_bad_impairment_value_exits_2(self):
        r = subprocess.run([sys.executable, "-I", self.script, "--a-listen", "1", "--a-target", "127.0.0.1:2",
                            "--b-listen", "3", "--b-target", "127.0.0.1:4", "--delay", "ab:x"],
                           capture_output=True, text=True, timeout=30)
        self.assertEqual(r.returncode, 2)


if __name__ == "__main__":
    unittest.main()
