#!/usr/bin/env python3
"""Layer boundary check for the firmware tree.

A file may include headers from its own layer and from layers below it, never
from a layer above. Order, lowest first:

    vendor  <  platform  <  profiles  <  products

Within platform, modules have their own order (drivers, core < io/modbus/rules/ota <
comms < runtime) so shared plumbing never reaches into higher-level modules.

Includes that break the rule today are listed in KNOWN below with the phase
that removes them. The check fails on any break that is not listed, and on a
listed one that no longer happens (so the list only shrinks).

    python3 scripts/check_layers.py
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCANNED = ["vendor", "platform", "profiles", "products"]
SKIP_PARTS = {"secondary-mcu", "build"}

LAYER_RANK = {"vendor": 0, "platform": 2, "profiles": 3, "products": 4}
PLATFORM_RANK = {"drivers": 0, "core": 0, "ota": 1, "io": 1, "modbus": 1, "rules": 1, "bootloader": 1, "comms": 2, "services": 3, "runtime": 4}

# (including file, included header): why it is allowed for now.
KNOWN: dict = {}

# Configuration headers a library expects its project to supply (FatFs, FreeRTOS, HAL):
# a lower layer may include these by design.
CONFIG_HEADERS = {"ffconf.h", "FreeRTOSConfig.h", "stm32f4xx_hal_conf.h", "usbd_conf.h"}
# Headers each product variant supplies to the shared layers (resolved through the include path):
# the variant's pin and channel profile. The product hardware itself is reached only through app_board.h.
# app_firmware.h is the product's identity (name, version, build label, OTA target), read by the shared
# health, log and hello code; each product has its own.
INJECTED_HEADERS = {"board_profile.h", "app_firmware.h"}

INCLUDE = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.M)


def rank(rel: Path) -> tuple[int, int]:
    top = rel.parts[0]
    sub = PLATFORM_RANK.get(rel.parts[1], 1) if top == "platform" and len(rel.parts) > 1 else 0
    return LAYER_RANK[top], sub


def main() -> int:
    files = [p for d in SCANNED for p in (ROOT / d).rglob("*") if p.suffix in {".c", ".h"}
             and not (SKIP_PARTS & set(p.relative_to(ROOT).parts))]
    by_name: dict[str, list[Path]] = {}
    for p in files:
        by_name.setdefault(p.name, []).append(p.relative_to(ROOT))

    problems, seen_known = [], set()
    for p in files:
        rel = p.relative_to(ROOT)
        for inc in INCLUDE.findall(p.read_text(errors="replace")):
            name = Path(inc).name
            targets = [t for t in by_name.get(name, []) if t != rel]
            if not targets or name in CONFIG_HEADERS or name in INJECTED_HEADERS:
                continue  # HAL/CMSIS/FreeRTOS or a generated header
            target = min(targets, key=rank)  # the lowest-layer copy (board_profile.h variants share a name)
            if rank(target) <= rank(rel):
                continue
            key, wild = (str(rel), name), (str(rel), "*")
            if key in KNOWN or wild in KNOWN:
                seen_known.add(key if key in KNOWN else wild)
                continue
            problems.append(f"{rel} includes {target} (a higher layer)")

    stale = sorted(k for k in KNOWN if k not in seen_known)
    for k in stale:
        problems.append(f"KNOWN entry no longer needed, remove it: {k[0]} -> {k[1]}")

    if problems:
        print("Layer check failed:")
        for line in problems:
            print("  " + line)
        return 1
    print(f"Layer check passed ({len(files)} files, {len(KNOWN)} known exceptions to remove in later phases)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
