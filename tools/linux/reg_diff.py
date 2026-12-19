#!/usr/bin/env python3
"""reg_diff.py <linux> <minikern> [--count N] [--ignore REG...]: did both
kernels touch the GPU's registers alike?

Each is a record of register accesses: the Linux oracle's (refs/linux-oracle/regs,
plan A8.4; plain or .xz) or minikern's, read from /dev/rio-gpu
(kernel/src/drivers/pvr/pvr_regs.h). Compared access by access, in order:
the kind, the register and the value. Times and function names are put aside,
and so are the registers named with --ignore (hex), whose values are addresses
that differ from run to run; that they are touched, and where in the order, is
still compared.

Compares as far as minikern's record goes, or --count accesses. Prints a
unified diff and how far it looked; exit 0 when there is none, 1 when there
is, 2 when a record is missing or empty. Host tool, as the rest here."""
import argparse
import difflib
import lzma
import re
import sys

ACCESS = re.compile(r"rio-reg ([rwp](?:32|64)) ([0-9a-f]+) (.*)$")


def accesses(path, ignore):
    with (lzma.open if path.endswith(".xz") else open)(path, "rt", encoding="ascii") as f:
        found = [ACCESS.search(line.rstrip()) for line in f]
    out = []
    for m in filter(None, found):
        kind, reg, value = m.groups()
        out.append(f"{kind} {reg} {'(address)' if int(reg, 16) in ignore else value}")
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("linux")
    ap.add_argument("minikern")
    ap.add_argument("--count", type=int, help="how many accesses to compare; default: all of minikern's")
    ap.add_argument("--ignore", type=lambda s: int(s, 16), nargs="*", default=[])
    a = ap.parse_args()
    try:
        linux, mine = accesses(a.linux, a.ignore), accesses(a.minikern, a.ignore)
    except (OSError, lzma.LZMAError) as e:
        print(f"reg_diff: {e}", file=sys.stderr)
        return 2
    count = a.count or len(mine)
    if not linux or not mine or count > len(mine):
        print(f"reg_diff: {len(linux)} and {len(mine)} accesses: nothing to compare {count} of", file=sys.stderr)
        return 2
    diff = list(difflib.unified_diff(linux[:count], mine[:count], a.linux, a.minikern, lineterm=""))
    print("\n".join(diff) if diff else f"the same {count} accesses (of {len(linux)} in Linux's record)")
    return 1 if diff else 0


if __name__ == "__main__":
    sys.exit(main())
