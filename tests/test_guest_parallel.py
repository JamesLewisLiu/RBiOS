"""Exercise guest scheduling with in-memory XML and mocked resident processes."""
from contextlib import redirect_stdout
import io
from pathlib import Path
import subprocess
import sys
import threading
import unittest
from unittest.mock import Mock, patch

with patch.object(sys, "path", [str(Path(__file__).resolve().parents[1] / "tools"), *sys.path]):
    import verify_original_guest_credit as guest


ROOT = Path("synthetic")
CONFIG = ROOT / "prop/ea3-config.xml"
OPTIONS = ROOT / "dev/nvram/coin.xml"
ROUTES = ("--multi-coin", "--multi-coin-touch", "--multi-service", "--multi-coin-timeout")


def trace(route):
    key = "service" if route == "--multi-service" else "slot1"
    lines = [f"POS /coin/{key} credits=1 remaining=1", f"POS /coin/{key} credits=2 remaining=0"]
    if route == "--multi-coin-timeout":
        lines.append("POS timeout balance=2 debit=0")
    lines.append("POS debit=1 balance=0 sounds=2 rules=35")
    for stage in (1, 2, 3):
        lines.extend([f"round {stage}", f"result flow={stage} score=100 "])
        if route == "--multi-coin-touch":
            lines.append(f"line pairs {stage}")
    lines.append("guest return -> 13 -> 14 -> 15 -> 16, balance=0")
    return "\n".join(lines).encode("ascii")


class GuestParallelTests(unittest.TestCase):
    def setUp(self):
        self.files = {CONFIG: b"<ea3><unused/><pos><coin/></pos></ea3>", OPTIONS: b"<coin/>"}
        subset = tuple(spec for spec in guest.ROUTES if spec[0] in ROUTES)
        self.assertEqual(tuple(spec[0] for spec in subset), ROUTES)
        self.process = Mock()
        for change in (patch.object(guest, "ROUTES", subset),
                       patch.object(Path, "read_bytes", autospec=True, side_effect=self.files.__getitem__),
                       patch.object(guest.subprocess, "run", self.process)):
            change.start()
            self.addCleanup(change.stop)

    def drive(self, **kwargs):
        output = io.StringIO()
        with redirect_stdout(output):
            guest.run(ROOT, Path("mock-resident"), **kwargs)
        return output.getvalue()

    def test_order_and_concurrency(self):
        def complete(command, *, input, capture_output, timeout):
            route = command[1]
            self.assertEqual(command, ["mock-resident", route, str(ROOT)])
            self.assertTrue(capture_output)
            self.assertEqual(timeout, 300)
            self.assertNotIn(b"unused", input)
            if route in ROUTES[:jobs]:
                started.wait(timeout=5)
            if jobs > 1 and route == "--multi-coin":
                self.assertTrue(touch_done.wait(5))
            completed.append(route)
            if route == "--multi-coin-touch":
                touch_done.set()
            return subprocess.CompletedProcess(command, 0, stderr=trace(route))

        self.process.side_effect = complete
        for jobs in (1, 2, 3, 4):
            with self.subTest(jobs=jobs):
                started = threading.Barrier(jobs)
                touch_done = threading.Event()
                completed = []
                self.process.reset_mock()
                output = self.drive() if jobs == 2 else self.drive(jobs=jobs)
                self.assertCountEqual(completed, ROUTES)
                self.assertEqual(len({call.kwargs["input"] for call in self.process.call_args_list}), 1)
                self.assertEqual([line.split()[1] for line in output.splitlines() if line.startswith("PASS --")],
                                 list(ROUTES))
                if jobs == 1:
                    self.assertEqual(completed, list(ROUTES))
                    serial = output
                else:
                    self.assertLess(completed.index("--multi-coin-touch"), completed.index("--multi-coin"))
                    self.assertEqual(output, serial)

    def test_timeout_and_exit_failure_stop_new_work(self):
        def fail(command, **kwargs):
            if command[1] == "--multi-coin":
                raise subprocess.TimeoutExpired(command, kwargs["timeout"])
            return subprocess.CompletedProcess(command, 2, stderr=b"fixture failed")

        self.process.side_effect = fail
        with self.assertRaises(RuntimeError) as caught:
            self.drive()
        self.assertEqual(self.process.call_count, 2)
        self.assertEqual(str(caught.exception).splitlines(), [
            "--multi-coin timed out after 300s", "--multi-coin-touch failed at fixture failed"])

    def test_touch_must_match_reference(self):
        def mismatch(command, **kwargs):
            data = trace(command[1])
            if command[1] == "--multi-coin-touch":
                data = data.replace(b"score=100", b"score=101")
            return subprocess.CompletedProcess(command, 0, stderr=data)

        self.process.side_effect = mismatch
        with self.assertRaisesRegex(ValueError, "unexpected filtered touch results"):
            self.drive()
        self.assertEqual(self.process.call_count, 2)

    def test_reject_changed_inputs(self):
        def change_input(command, **kwargs):
            self.files[path] += b" "
            return subprocess.CompletedProcess(command, 0, stderr=trace(command[1]))

        self.process.side_effect = change_input
        for path in (CONFIG, OPTIONS):
            with self.subTest(path=path), self.assertRaisesRegex(ValueError, "Cabinet configuration changed"):
                self.drive(jobs=1)
        self.assertEqual(self.process.call_count, 2)

    def test_timeout_does_not_hide_fixture_change(self):
        def timeout(command, **kwargs):
            self.files[OPTIONS] += b" "
            raise subprocess.TimeoutExpired(command, kwargs["timeout"])

        self.process.side_effect = timeout
        with self.assertRaises(RuntimeError) as caught:
            self.drive(jobs=1)
        self.assertIn("timed out", str(caught.exception))
        self.assertIn("Cabinet configuration changed", str(caught.exception))
        self.process.assert_called_once()

    def test_invalid_job_counts(self):
        for jobs in (0, 5):
            with self.assertRaises(ValueError):
                self.drive(jobs=jobs)
        self.process.assert_not_called()


if __name__ == "__main__":
    unittest.main()
