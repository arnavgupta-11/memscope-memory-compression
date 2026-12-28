"""Builds Python data, computes with it, then pauses so that MemScope can measure it."""

import argparse
import array
import os
import random
import signal

WORDS = ("amber", "basalt", "cedar", "delta", "ember", "fjord", "grove", "harbor")


def build_objects(count):
    """Ordinary Python data: records as dictionaries holding strings, integers and lists."""
    rng = random.Random(1)
    records = [
        {
            "id": number,
            "name": f"{rng.choice(WORDS)} {rng.choice(WORDS)} {number}",
            "score": rng.randrange(1_000_000),
            "tags": [rng.choice(WORDS) for _ in range(3)],
        }
        for number in range(count)
    ]
    by_name = {record["name"]: record for record in records}
    total = 0
    for _ in range(3):
        total += sum(record["score"] for record in by_name.values())
    return records, by_name, total


def build_numbers(count):
    """Packed numeric arrays: half random floating point, half small counts."""
    rng = random.Random(1)
    measurements = array.array("d", (rng.random() for _ in range(count)))
    counts = array.array("q", (int(rng.random() * 1000) for _ in range(count)))
    total = 0.0
    for _ in range(3):
        total += sum(map(float.__mul__, measurements, map(float, counts)))
    return measurements, counts, total


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kind", choices=("objects", "numbers"))
    parser.add_argument("count", type=int)
    arguments = parser.parse_args()
    build = build_objects if arguments.kind == "objects" else build_numbers
    data = build(arguments.count)
    # MemScope ends the process here. The variable keeps the data alive until then.
    os.kill(os.getpid(), signal.SIGSTOP)
    del data


if __name__ == "__main__":
    main()
