"""Drive the mounted guest route with only the supplied POS rules and coin options."""

import argparse
from pathlib import Path
import subprocess
import xml.etree.ElementTree as ET

from verify_original_launcher import events


def tokens(raw):
    # Reuse the launcher's syntax adapter. PropertyWire receives encoding
    # and XML events. The native AVS builder owns all field types.
    stream = events(raw)
    yield next(stream).split()[1]
    yield from stream


def run(root, executable):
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
    reference = None
    for route, key, timeout in (
        ("--multi-coin", "slot1", False),
        ("--multi-coin-touch", "slot1", False),
        ("--multi-switch", "slot1", False),
        ("--multi-reflec", "slot1", False),
        ("--multi-bigbang", "slot1", False),
        ("--multi-hold", "slot1", False),
        ("--multi-fullcombo", "slot1", False),
        ("--multi-excellent", "slot1", False),
        ("--multi-service", "service", False),
        ("--multi-coin-timeout", "slot1", True),
    ):
        result = subprocess.run(
            [str(executable), route, str(root)], input=wire, capture_output=True, timeout=300
        )
        lines = result.stderr.decode("utf-8", errors="replace").splitlines()
        if result.returncode:
            raise RuntimeError(f"{route} failed at {lines[-1] if lines else result.returncode}")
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
        if route == "--multi-coin":
            if len(results) != 3:
                raise ValueError("Missing reference results")
            reference = results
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
        if config.read_bytes() != original or options.read_bytes() != coin:
            raise ValueError("Cabinet configuration changed")
        print("PASS", route, *expected, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    run(args.root.resolve(), args.executable.resolve())
