#!/usr/bin/env python3
"""Device contract guard: every MQTT topic and JSON field name the firmware writes.

Collects, from the shared firmware (platform/, profiles/), each C string literal that names an MQTT topic
(d2c/..., c2d/...) or contains a JSON key (\"name\":). The sorted list must match
tests/host/golden/contract_strings.txt. A difference means a topic or a field a unit sends may have changed:
it is a device contract change (see the cloud repo's CLAUDE.md), not something to regenerate quietly.

    python3 tests/host/contract_strings.py            # check
    python3 tests/host/contract_strings.py --write    # only for an agreed, recorded contract change
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GOLDEN = ROOT / "tests/host/golden/contract_strings.txt"
LITERAL = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
JSON_KEY = re.compile(r'\\"([A-Za-z_][A-Za-z0-9_]*)\\"\s*:')


def collect():
    found = []
    for base in ("platform", "profiles"):
        for path in sorted((ROOT / base).rglob("*.[ch]")):
            if "bootloader" in path.parts:
                continue
            text = path.read_text(errors="replace")
            text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
            text = re.sub(r"(?m)^\s*//.*$", "", text)
            for lit in LITERAL.findall(text):
                if re.search(r"\b(d2c|c2d)/", lit) or JSON_KEY.search(lit):
                    found.append(lit)
    return sorted(found)


def main():
    lines = collect()
    body = "\n".join(lines) + "\n"
    if "--write" in sys.argv:
        GOLDEN.write_text(body)
        print(f"wrote {len(lines)} strings")
        return 0
    want = GOLDEN.read_text().splitlines()
    if want == lines:
        print(f"contract strings unchanged ({len(lines)})")
        return 0
    import difflib
    sys.stdout.writelines(difflib.unified_diff([l + "\n" for l in want], [l + "\n" for l in lines], "golden", "now"))
    print("contract strings changed: this is a device contract change", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
