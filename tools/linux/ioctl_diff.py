#!/usr/bin/env python3
"""ioctl_diff.py <a> <b>: do two traces ask the GPU the same, and get the same?

Each is a trace of minikern's /dev/rio-drmtrace (kernel/src/kernel/drm_trace.h)
or an strace -X raw of the Linux oracle (refs/linux-oracle/strace, plan A8.1),
plain or .xz. Only DRM requests count, in their order. What differs between
any two runs is put aside first:
  - pointers into the program and a buffer's mmap offset (`P`), and absolute
    times (`T`);
  - handles: a new one is the lowest number no live one has, #1 first (Linux
    uses a number again after it is given back, minikern never does), and one
    that names nothing is `?`;
  - which descriptor or client asked.

Prints a unified diff; exit 0 when there is none, 1 when there is, 2 when a
trace cannot be read. Host tool for the Linux oracle, like the rest of this
directory (plan C6.5)."""
import difflib
import errno
import lzma
import re
import sys

from trace_summary import DRM

CALL = re.compile(r'ioctl\((\d+), (0x[0-9a-f]+), (?:"((?:\\x[0-9a-f]{2})*)"|(NULL|0x?[0-9a-f]*))'
                  r'(?: => "((?:\\x[0-9a-f]{2})*)")?\) = (-?\d+)(?: (E\w+))?')
UNFINISHED = re.compile(r"^(\d+) .*?(ioctl\(.*) <unfinished \.\.\.>$")
RESUMED = re.compile(r"^(\d+) .*?<\.\.\. ioctl resumed>(.*)$")
NAMES = {**DRM, 0xC4: "SYNCOBJ_RESET", 0xC5: "SYNCOBJ_SIGNAL", 0xCA: "SYNCOBJ_TIMELINE_WAIT",
         0xCB: "SYNCOBJ_QUERY", 0xCD: "SYNCOBJ_TIMELINE_SIGNAL"}
FOREVER = (0, 2**63 - 1)

# Where each request's structure (include/uapi/drm/drm.h, pvr_drm.h) holds an
# 8-byte pointer (or an offset only its kernel understands), an 8-byte
POINTERS = {0x00: (24, 40, 56), 0x40: (8,), 0x42: (8,), 0x47: (16,), 0x4D: (8,), 0xA0: (0, 8, 16, 24),
            0xC3: (0,), 0xC4: (0,), 0xC5: (0,), 0xCA: (0, 8), 0xCB: (0, 8), 0xCD: (0, 8)}
TIMES = {0xC3: (8,), 0xCA: (16,)}
CREATES = (0x41, 0x43, 0x47, 0x49, 0x4B, 0xBF)
DESTROYS = (0x09, 0x44, 0x48, 0x4A, 0x4C, 0xC0)
ERRNO = {**errno.errorcode, 95: "EOPNOTSUPP"}  # Python knows its other name
HANDLES = {0x09: ((0, "bo"),), 0x41: ((8, "bo"),), 0x42: ((0, "bo"),), 0x43: ((0, "vm"),), 0x44: ((0, "vm"),),
           0x45: ((0, "vm"), (16, "bo")), 0x46: ((0, "vm"),),
           0x47: ((12, "context"), (28, "vm")), 0x48: ((0, "context"),),
           0x49: ((24, "vm"), (28, "list")), 0x4A: ((0, "list"),),
           0x4B: ((80, "list"), (84, "list"), (132, "target")), 0x4C: ((0, "target"),),
           0xBF: ((0, "sync"),), 0xC0: ((0, "sync"),), 0xCC: ((0, "sync"), (4, "sync"))}


class Trace:
    """One trace as comparable lines."""

    def __init__(self, path):
        self.handles = {}
        self.lines = []
        opener = lzma.open if path.endswith(".xz") else open
        with opener(path, "rt", errors="replace") as text:
            for call in self.whole_calls(text):
                self.take(call)

    @staticmethod
    def whole_calls(text):
        """Calls strace split between two threads' lines are joined again."""
        waiting = {}
        for line in text:
            began, ended = UNFINISHED.match(line.rstrip()), RESUMED.match(line.rstrip())
            if began:
                waiting[began[1]] = began[2]
            elif ended:
                yield waiting.pop(ended[1], "") + ended[2]
            else:
                yield line

    def take(self, call):
        found = CALL.search(call)
        if not found or int(found[2], 16) >> 8 & 0xFF != ord("d"):
            return
        who, code, number = found[1], int(found[2], 16), int(found[2], 16) & 0xFF
        before = self.plain(who, number, found[3]) if found[3] is not None else "NULL"
        new = number in CREATES and found[6] == "0"
        after = "" if found[5] is None else " => " + self.plain(who, number, found[5], new)
        result = found[7] or (found[6] if int(found[6]) >= 0 else ERRNO[-int(found[6])])
        self.lines.append(f"{NAMES.get(number, hex(number))} {code:#010x} {before}{after} = {result}")
        if number in DESTROYS and found[6] == "0":
            at, kind = HANDLES[number][0]
            data = bytes.fromhex(found[3].replace("\\x", ""))
            self.handles.get((who, kind), {}).pop(int.from_bytes(data[at:at + 4], "little"), None)

    def plain(self, who, number, escaped, new=False):
        data = bytes.fromhex(escaped.replace("\\x", ""))
        fields = {}
        for at in POINTERS.get(number, ()):
            fields[at] = (8, "P" if any(data[at:at + 8]) else "0")
        for at in TIMES.get(number, ()):
            value = int.from_bytes(data[at:at + 8], "little", signed=True)
            fields[at] = (8, str(value) if value in FOREVER else "T")
        for at, kind in HANDLES.get(number, ()):
            fields[at] = (4, self.handle(who, kind, int.from_bytes(data[at:at + 4], "little"), new))
        shown, at = [], 0
        while at < len(data):
            size, text = fields.get(at, (4, None))
            shown.append(text or data[at:at + size][::-1].hex().lstrip("0") or "0")
            at += size
        return "{" + " ".join(shown) + "}"

    def handle(self, who, kind, value, new):
        if value == 0:
            return "0"
        known = self.handles.setdefault((who, kind), {})
        if value not in known and not new:
            return "?"
        if value not in known:
            known[value] = next(n for n in range(1, len(known) + 2) if n not in known.values())
        return f"#{known[value]}"


def main():
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    try:
        a, b = (Trace(path).lines for path in sys.argv[1:])
    except (OSError, lzma.LZMAError) as error:
        print(f"ioctl_diff: {error}", file=sys.stderr)
        return 2
    if not a or not b:
        print("ioctl_diff: no DRM request in one of them", file=sys.stderr)
        return 2
    changes = list(difflib.unified_diff(a, b, *sys.argv[1:], lineterm=""))
    print("\n".join(changes) if changes else f"the same {len(a)} requests, the same answers")
    return 1 if changes else 0


if __name__ == "__main__":
    sys.exit(main())
