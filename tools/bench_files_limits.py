#!/usr/bin/env python3
"""The pack read gate's limits (Task 13's rule): per operation and system, the highest gated ratio measured (the median of a job's
processes, as check_bench.py gates it) times 1.25, rounded up to 0.1.

    python -I tools/bench_files_limits.py <gate folder>...

Each gate folder is one job's tools/bench_files_gate.py --out-dir (its files-<n>.json). The system is the machine line's "os" (its
first word: Windows or Linux). The ratios are read as decimals (json parse_float=Decimal) and every step is exact decimal arithmetic,
so a measured 36.640 gives 45.8, never 45.9 from a binary rounding error; a ratio recorded as 36.6402 gives 45.9, as it should.
Prints one line per system and operation: the jobs, the lowest and highest median, the CPU of the highest, and the limit; then the
--limit arguments for ci.yml. Exit codes: 0 done, 2 a folder without results or a malformed file.
"""

import json
import sys
from decimal import ROUND_CEILING, Decimal
from pathlib import Path

FACTOR = Decimal("1.25")
STEP = Decimal("0.1")


def limit(highest) -> Decimal:
    """highest times 1.25, rounded up to the next multiple of 0.1, exactly."""
    value = Decimal(str(highest)) * FACTOR
    return (value / STEP).to_integral_value(rounding=ROUND_CEILING) * STEP


def median(values: list) -> Decimal:
    ordered = sorted(values)
    middle = len(ordered) // 2
    return ordered[middle] if len(ordered) % 2 else (ordered[middle - 1] + ordered[middle]) / 2


def read(path: Path) -> tuple:
    machine = None
    ratios = {}
    for raw in path.read_text(encoding="utf-8").splitlines():
        if not raw.strip():
            continue
        record = json.loads(raw, parse_float=Decimal)
        if "machine" in record:
            machine = record["machine"]
        else:
            ratios[record["op"]] = Decimal(record["ratio"])
    if machine is None or not ratios:
        raise ValueError(f"{path}: no machine line or no results")
    return machine, ratios


def main(argv=None) -> int:
    folders = [Path(arg) for arg in (sys.argv[1:] if argv is None else argv)]
    if not folders:
        print(__doc__, file=sys.stderr)
        return 2
    seen = {}
    try:
        for folder in folders:
            files = sorted(folder.glob("files-*.json"))
            if not files:
                raise ValueError(f"{folder}: no files-<n>.json")
            runs = [read(path) for path in files]
            machine = runs[0][0]
            system = str(machine["os"]).split()[0]
            for op in runs[0][1]:
                value = median([ratios[op] for _, ratios in runs])
                seen.setdefault((system, op), []).append((value, machine["cpu"]))
    except (OSError, ValueError, KeyError, json.JSONDecodeError) as error:
        print(f"bench_files_limits: {error}", file=sys.stderr)
        return 2
    arguments = {}
    for (system, op), values in sorted(seen.items()):
        low = min(value for value, _ in values)
        high, cpu = max(values)
        result = limit(high)
        arguments.setdefault(system, []).append(f"--limit {op}={result}")
        print(f"{system} {op}: {len(values)} jobs, medians {low}-{high} (highest on {cpu}), limit {result}")
    for system, parts in arguments.items():
        print(f"{system}: " + " ".join(parts))
    return 0


if __name__ == "__main__":
    sys.exit(main())
