#!/usr/bin/env python3
"""fw_diff.py <linux> <minikern>: is the GPU's firmware told the same?

Each is a dump of the firmware's memory before it starts: the Linux oracle's
(patches/linux/7.3.9/0010) or minikern's /dev/rio-gpu-memory, after `sleep` and
`rewind` (kernel/src/kernel/pvrdev.h). Compared object by object in the order in
which both make them: its address and size, then its bytes as 32-bit words.

What must differ is named here and set aside: physical addresses, which are
where each kernel found memory, and Linux's own pointers, which the firmware
does not read. Prints every other difference; exit 0 when there is none, 1 when
there is, 2 when a dump is missing or empty. Host tool, as the rest here."""
import re
import sys

PLACE = re.compile(r"rio-fw (\d+) at ([0-9a-f]+) size (\d+)")
LINE = re.compile(r"rio-fw (\d+) \+([0-9a-f]+) ([0-9a-f]{64})")
NAMES = ("code data connection kccb_ctl kccb fwccb_ctl fwccb kccb_answers power_sync hwrinfo mmucache_sync sysdata "
         "fault_page gpu_util runtime_cfg trace0 trace1 trace_ctl osdata osinit sysinit").split()
# object, first byte, bytes, what it is
ADDRESSES = [
    (1, 0x3000, 8, "the stack"),
    (1, 0x3010, 32, "the processor's page table"),
    (17, 0x10, 8, "Linux's pointer to trace 0"),
    (17, 0x1b8, 8, "Linux's pointer to trace 1"),
    (20, 0x0, 8, "the fault page"),
]


def read(path):
    places, words = {}, {}
    with open(path, encoding="ascii", errors="replace") as f:
        for text in f:
            if m := PLACE.search(text):
                places[int(m[1])] = (int(m[2], 16), int(m[3]))
            elif m := LINE.search(text):
                raw = bytes.fromhex(m[3])
                for i in range(0, 32, 4):
                    words[int(m[1]), int(m[2], 16) + i] = int.from_bytes(raw[i:i + 4], "little")
    return places, words


def why_not(n, at):
    return next((why for obj, first, size, why in ADDRESSES if obj == n and first <= at < first + size), None)


def main():
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    try:
        (places_a, a), (places_b, b) = read(sys.argv[1]), read(sys.argv[2])
    except OSError as e:
        print(f"fw_diff: {e}", file=sys.stderr)
        return 2
    if not a or not b:
        print("fw_diff: no bytes in one of them", file=sys.stderr)
        return 2
    wrong, aside = 0, set()
    for n in sorted(places_a.keys() | places_b.keys()):
        if places_a.get(n) != places_b.get(n):
            print(f"{NAMES[n]}: {places_a.get(n)} and {places_b.get(n)}")
            wrong += 1
    for n, at in sorted(a.keys() | b.keys()):
        x, y = a.get((n, at), 0), b.get((n, at), 0)
        if x != y and why_not(n, at):
            aside.add(f"{NAMES[n]}+{at & ~7:#x}: {why_not(n, at)}")
        elif x != y:
            print(f"{NAMES[n]} +{at:#x}: {x:#010x} and {y:#010x}")
            wrong += 1
    print(f"{len(places_a)} objects, {len(a.keys() | b.keys())} words, {wrong} differences; set aside, as addresses:")
    print("\n".join("  " + s for s in sorted(aside)))
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
