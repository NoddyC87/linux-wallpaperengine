#!/usr/bin/env python3
"""Recounts the summary table at the end of docs/PARITY.md from the rows above it.

    tools/parity-summary.py          rewrite the table
    tools/parity-summary.py --check  exit 1 when the table is out of date
"""
import re
import sys
from pathlib import Path

STATUSES = ["missing", "partial", "done", "verified", "inferred", "excluded"]
path = Path(__file__).resolve().parent.parent / "docs/PARITY.md"
text = path.read_text()
body, marker, _ = text.partition("\n## Summary\n")
if not marker:
    sys.exit("docs/PARITY.md has no '## Summary' section")

counts: dict[str, dict[str, int]] = {}
section = None
for line in body.splitlines():
    if heading := re.match(r"## (\d+\. .+)", line):
        section = heading.group(1)
        counts[section] = dict.fromkeys(STATUSES, 0)
    elif section and line.startswith("|"):
        cells = [cell.strip() for cell in line.strip("|").split("|")]
        for cell in cells[1:3]:  # the status is the second or third column
            if cell in STATUSES:
                counts[section][cell] += 1
                break

lines = [
    "",
    "## Summary",
    "",
    "Rows per status in each section, counted from the tables above by `tools/parity-summary.py`.",
    "Grouped rows (for example the builtin uniform groups) count as one row each.",
    "",
    "| Section | " + " | ".join(STATUSES) + " | Total |",
    "|" + "---|" * (len(STATUSES) + 2),
]
totals = dict.fromkeys(STATUSES, 0)
for name, row in counts.items():
    lines.append(f"| {name} | " + " | ".join(str(row[s]) for s in STATUSES) + f" | {sum(row.values())} |")
    for status in STATUSES:
        totals[status] += row[status]
lines.append("| **Total** | " + " | ".join(f"**{totals[s]}**" for s in STATUSES) + f" | **{sum(totals.values())}** |")
updated = body + "\n".join(lines) + "\n"

if "--check" in sys.argv:
    sys.exit(0 if updated == text else "docs/PARITY.md: the summary table is out of date (run tools/parity-summary.py)")
path.write_text(updated)
print(f"{sum(totals.values())} rows: " + ", ".join(f"{totals[s]} {s}" for s in STATUSES))
