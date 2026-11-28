#!/usr/bin/env python3
"""Summarize allocated linker inputs. LTO contributions remain explicitly shared."""
import collections
import json
from pathlib import Path
import re

root = Path(__file__).resolve().parents[1]
text = (root / "firmware/build/firmware.map").read_text().split("Linker script and memory map", 1)[1]
groups = collections.defaultdict(lambda: {"flash_code_constants": 0, "ram_data_bss": 0})
pending = None
for line in text.splitlines():
    if line.startswith("Cross Reference Table"):
        break
    match = re.match(r"^ (\.[^\s]+)(?:\s+(0x[\da-f]+)\s+(0x[\da-f]+)\s+(\S+))?\s*$", line)
    if match:
        section = match[1]
        if match[2]:
            addr, size, file = int(match[2], 16), int(match[3], 16), match[4]
        else:
            pending = section
            continue
    else:
        match = re.match(r"^\s+(0x[\da-f]+)\s+(0x[\da-f]+)\s+(\S+)$", line)
        if not match or pending is None:
            pending = None
            continue
        section = pending
        addr, size, file = int(match[1], 16), int(match[2], 16), match[3]
    pending = None
    if file.endswith(".o") and ".ltrans" in file:
        group = "LTO: App + Platform + HAL, merged"
    elif ".a(" in file:
        group = re.search(r"([^/]+\.a)\(", file)[1]
    else:
        group = Path(file).name
    if 0x08000000 <= addr < 0x08007000:
        groups[group]["flash_code_constants"] += size
    elif 0x20000000 <= addr < 0x20003000 and section.startswith((".data", ".bss")):
        groups[group]["ram_data_bss"] += size
        if section.startswith(".data"):
            groups[group]["flash_code_constants"] += size

out = root / "docs/metrics/lab3"
(out / "memory-groups.json").write_text(json.dumps(groups, indent=2))
rows = ["| Linked contribution | Flash bytes | RAM data/bss bytes |", "|---|---:|---:|"]
for name, values in groups.items():
    if any(values.values()):
        rows.append(f"| {name} | {values['flash_code_constants']} | {values['ram_data_bss']} |")
rows += ["", "This is a linked-input breakdown. Padding and linker reservations are separate.",
         "LTO merges application, platform and HAL; assigning that bucket to individual C files would be false precision."]
(out / "memory-groups.md").write_text("\n".join(rows) + "\n")
print("\n".join(rows))
