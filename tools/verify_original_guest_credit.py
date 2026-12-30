"""Drive the mounted guest route with only the supplied POS rules and coin options."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import xml.etree.ElementTree as ET

from verify_original_launcher import events


# Only mounted, read-only resident routes belong here. The no-argument
# resident test owns a writable fixture and must stay outside this pool.
ROUTES = (
    ("--multi-coin", "slot1", False),
    ("--multi-coin-touch", "slot1", False),
    ("--multi-switch", "slot1", False),
    ("--multi-reflec", "slot1", False),
    ("--multi-bigbang", "slot1", False),
    ("--multi-hold", "slot1", False),
    ("--multi-fullcombo", "slot1", False),
    ("--multi-excellent", "slot1", False),
    ("--multi-danger", "slot1", False),
    ("--multi-clock", "slot1", False),
    ("--multi-retire", "slot1", False),
    ("--multi-service", "service", False),
    ("--multi-coin-timeout", "slot1", True),
)
JOB_COUNTS = range(1, 5)
DEFAULT_JOBS = 2
PROCESS_TIMEOUT = 300


def tokens(raw):
    # Reuse the launcher's syntax adapter. PropertyWire receives encoding
    # and XML events. The native AVS builder owns all field types.
    stream = events(raw)
    yield next(stream).split()[1]
    yield from stream


def run(root, executable, jobs=DEFAULT_JOBS):
    if jobs not in JOB_COUNTS:
        raise ValueError("jobs must be between 1 and 4")
    config = root / "prop/ea3-config.xml"
    options = root / "dev/nvram/coin.xml"
    original, coin = config.read_bytes(), options.read_bytes()
    # Exclude every unrelated section, including cabinet identifiers.
    if b"<!DOCTYPE" in original.upper() or b"<!ENTITY" in original.upper():
        raise ValueError("Unsupported EA3 XML fixture")
    rules = ET.fromstring(original.decode("cp932")).find("pos/coin")
    if rules is None:
        raise ValueError("Missing EA3 POS table")
    document = b"<ea3><pos>" + ET.tostring(rules, encoding="utf-8") + b"</pos></ea3>"
    wire = ("\n".join((*tokens(document), *tokens(coin))) + "\n").encode("ascii")

    def launch(route):
        try:
            result = subprocess.run(
                [str(executable), route, str(root)], input=wire, capture_output=True, timeout=PROCESS_TIMEOUT
            )
        except subprocess.TimeoutExpired as exc:
            raise RuntimeError(f"{route} timed out after {exc.timeout}s") from exc
        lines = result.stderr.decode("utf-8", errors="replace").splitlines()
        if result.returncode:
            raise RuntimeError(f"{route} failed at {lines[-1] if lines else result.returncode}")
        return lines

    reference = None

    def verify(route, key, timeout, lines):
        nonlocal reference
        expected = [
            f"POS /coin/{key} credits=1 remaining=1",
            f"POS /coin/{key} credits=2 remaining=0",
        ]
        if timeout:
            expected.append("POS timeout balance=2 debit=0")
        expected.append("POS debit=1 balance=0 sounds=2 rules=35")
        if [line for line in lines if line.startswith("POS ")] != expected:
            raise ValueError(f"{route} credit trace mismatch")
        if [line.split()[1] for line in lines if line.startswith("round ")] != ["1", "2", "3"]:
            raise ValueError(f"{route} incomplete guest session")
        results = [line for line in lines if line.startswith("result flow=")]
        if route == "--multi-coin" and len(results) != 3:
            raise ValueError("Missing reference results")
        if route == "--multi-coin-touch":
            pairs = [line for line in lines if line.startswith("line pairs ")]
            if len(pairs) != 3 or results != reference:
                raise ValueError(f"{route} unexpected filtered touch results {pairs} {results}")
            print("PASS matched three reference results", *pairs, flush=True)
        if route == "--multi-reflec":
            launches = [line for line in lines if line.startswith("JR stage=")]
            if len(launches) != 3 or len(results) != 3:
                raise ValueError("Missing Just Reflec stages")
            for expected_count, launch, before, after in zip((6, 0, 0), launches, reference, results):
                count = int(launch.split("launched=")[1].split()[0])
                expected_score = int(before.split("score=")[1].split()[0]) + 10 * count
                if count != expected_count or int(after.split("score=")[1].split()[0]) != expected_score:
                    raise ValueError(f"Unexpected Just Reflec score {launch} {before} {after}")
                print("PASS", launch, after, flush=True)
        if route in ("--multi-fullcombo", "--multi-excellent"):
            combo = [line for line in lines if line.startswith("combo awards=")]
            score, rate, mask = (944, 10000, 16208) if route == "--multi-excellent" else (942, 9977, 16133)
            if (len(results) != 3 or f" score={score} " not in results[0] or f" rate={rate} " not in results[0]
                    or combo != [f"combo awards=1 mask={mask} start=5886 end=6065 updates=180 sounds=1/1"]):
                raise ValueError(f"Unexpected combo result {combo} {results}")
            print("PASS", *combo, results[0], flush=True)
        if route == "--multi-hold":
            contacts = [line for line in lines if line.startswith("hold contacts ")]
            if (len(results) != 3 or " score=817 " not in results[0] or
                    contacts != ["hold contacts down=3 up=3 heads=3 tails=3 local sparks=272"]):
                raise ValueError(f"Unexpected long note feedback {contacts} {results}")
            print("PASS", contacts[0], results[0], flush=True)
        if route == "--multi-retire":
            exits = [line for line in lines if line.startswith("retirement ticks=")]
            if (exits != ["retirement ticks=121 moving=120 judgments=19 cue=1 launched=37/43"]
                    or len(results) != 3 or results[:2] != reference[:2]
                    or " score=0 rival=42 rate=0 recorded=8 just=0 clear=1 outcome=2" not in results[2]):
                raise ValueError(f"Unexpected stage retirement {exits} {results}")
            print("PASS", exits[0], results[2], flush=True)
        if route == "--multi-clock":
            clocks = [line for line in lines if line.startswith("clock lead=")]
            if (clocks != ["clock lead=67 lag=-67 extra=3 held=3 frames=6006"] or results != reference):
                raise ValueError(f"Unexpected clock correction {clocks} {results}")
            print("PASS", clocks[0], results[0], flush=True)
        if route == "--multi-danger":
            warnings = [line for line in lines if line.startswith("danger start=")]
            if (warnings != ["danger start=933 end=3940 frames=3007 opaque=2967 skipped=5"]
                    or len(results) != 3 or " score=912 " not in results[0]):
                raise ValueError(f"Unexpected life warning feedback {warnings} {results}")
            print("PASS", warnings[0], results[0], flush=True)
        if route == "--multi-bigbang":
            bursts = [line for line in lines if line.startswith("flash local=")]
            if (len(results) != 3 or len(bursts) != 3 or " score=799 " not in results[0]
                    or bursts[0] != "flash local=83 rival=0 bigbang=14"):
                raise ValueError(f"Unexpected Big Bang feedback {bursts} {results}")
            print("PASS", bursts[0], results[0], flush=True)
        if route == "--multi-switch":
            switches = [line for line in lines if line.startswith("WHITE HARD switches=")]
            if len(switches) != 1 or len(results) != 3 or results[:2] != reference[:2]:
                raise ValueError("Incomplete WHITE HARD route or unexpected earlier results")
            print("PASS", *switches, results[2], flush=True)
        if "guest return -> 13 -> 14 -> 15 -> 16, balance=0" not in lines:
            raise ValueError(f"{route} failed to return to title")
        if route == "--multi-coin":
            reference = results
        print("PASS", route, *expected, flush=True)

    # Drain each bounded group in route order. This keeps reference comparisons
    # and logs serial, and no further processes are queued after a failed group.
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        for start in range(0, len(ROUTES), jobs):
            batch = [(spec, pool.submit(launch, spec[0])) for spec in ROUTES[start:start + jobs]]
            failures = []
            for (route, key, timeout), future in batch:
                try:
                    lines = future.result()
                except (OSError, RuntimeError) as exc:
                    failures.append((route, exc))
                    lines = None
                try:
                    # Compare both inputs byte for byte even on timeout or a nonzero exit.
                    if (config.read_bytes(), options.read_bytes()) != (original, coin):
                        raise ValueError("Cabinet configuration changed")
                    if lines is not None and (reference is not None or route == "--multi-coin"):
                        verify(route, key, timeout, lines)
                except (OSError, ValueError, IndexError) as exc:
                    failures.append((route, exc))
            if len(failures) == 1:
                raise failures[0][1]
            if failures:
                raise RuntimeError("\n".join(str(exc) if str(exc).startswith(route) else f"{route}: {exc}"
                                             for route, exc in failures))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--jobs", type=int, choices=JOB_COUNTS, default=DEFAULT_JOBS,
                        help="Concurrent read-only guest processes (default: %(default)s)")
    args = parser.parse_args()
    run(args.root.resolve(), args.executable.resolve(), args.jobs)
