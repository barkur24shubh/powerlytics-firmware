#!/usr/bin/env python3
"""Every firmware target (variant.cmake FW_TARGET) must be unique across all products.

The target is what the bootloader verifies OTA signatures with and what a DeviceModel's firmwareTarget
names, so two variants sharing one could install each other's images.

Naming: a new variant's target is "<product>-<board>" (skymetric-b1-v4-c). Powerlytics' first targets keep
their board-only names because units in the field already carry them; renaming them would be a
device-contract change.

    python3 scripts/check_targets.py
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LEGACY = {"b1-v4-c", "b1-beta-c"}
TARGET = re.compile(r"^set\(FW_TARGET\s+([^\s)]+)", re.M)
SHAPE = re.compile(r"^[a-z0-9]+(?:-[a-z0-9]+)*$")


def main() -> int:
    seen: dict[str, str] = {}
    problems = []
    for f in sorted(ROOT.glob("products/*/variants/*/variant.cmake")):
        rel = str(f.relative_to(ROOT))
        product = f.parts[-4]
        m = TARGET.search(f.read_text())
        if not m:
            problems.append(f"{rel}: no FW_TARGET")
            continue
        target = m.group(1)
        if target in seen:
            problems.append(f"firmware target {target} is used by both {seen[target]} and {rel}")
        seen[target] = rel
        if not SHAPE.match(target) or len(target) >= 32:
            problems.append(f"{rel}: FW_TARGET {target} must be lowercase words joined by '-', under 32 characters")
        if not target.startswith(product + "-") and target not in LEGACY:
            problems.append(f"{rel}: FW_TARGET {target} must start with the product name ({product}-)")
    for p in problems:
        print(p, file=sys.stderr)
    if problems:
        return 1
    print(f"Firmware targets unique ({len(seen)}): {', '.join(sorted(seen))}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
