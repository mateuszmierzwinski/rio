#!/usr/bin/env python3
"""trace_summary.py <repository root>: what the ladder asks of the kernel.

Reads the strace captures of plan A8.1 (refs/linux-oracle/strace) and the
system calls of the musl programs (B0.2), and writes:
  refs/linux-oracle/mesa-syscalls.txt   the calls per test (B0.1)
  refs/linux-oracle/mesa-files.txt      paths under /sys, /proc, /dev (A8.2)
  refs/linux-oracle/mesa-drm-ioctls.txt the DRM requests per test (for C6)
  docs/gpu/syscall_gap.md               all of it against minikern's tables (B0.3)

Host tool for the Linux oracle, like the rest of this directory."""
import collections
import glob
import lzma
import os
import re
import sys

TESTS = ["T1", "T2", "T3", "T4", "T5"]
CALL = re.compile(r"^\d+\s+[\d:.]+ (\w+)\((.*)$")
PATH_CALLS = {"openat", "newfstatat", "faccessat", "readlinkat", "statx", "statfs", "execve"}
NAMES = {"syscall_0x102": "riscv_hwprobe", "clone3": "clone3"}
DRM = {0x00: "VERSION", 0x09: "GEM_CLOSE", 0x0C: "GET_CAP", 0xA0: "MODE_GETRESOURCES",
       0xBF: "SYNCOBJ_CREATE", 0xC0: "SYNCOBJ_DESTROY", 0xC3: "SYNCOBJ_WAIT", 0xCC: "SYNCOBJ_TRANSFER",
       0x40: "PVR_DEV_QUERY", 0x41: "PVR_CREATE_BO", 0x42: "PVR_GET_BO_MMAP_OFFSET",
       0x43: "PVR_CREATE_VM_CONTEXT", 0x44: "PVR_DESTROY_VM_CONTEXT", 0x45: "PVR_VM_MAP",
       0x46: "PVR_VM_UNMAP", 0x47: "PVR_CREATE_CONTEXT", 0x48: "PVR_DESTROY_CONTEXT",
       0x49: "PVR_CREATE_FREE_LIST", 0x4A: "PVR_DESTROY_FREE_LIST",
       0x4B: "PVR_CREATE_HWRT_DATASET", 0x4C: "PVR_DESTROY_HWRT_DATASET", 0x4D: "PVR_SUBMIT_JOBS"}


class Traces:
    """The five captures, counted."""

    def __init__(self, directory):
        self.calls = collections.defaultdict(collections.Counter)
        self.errors = collections.defaultdict(set)
        self.files = collections.defaultdict(set)
        self.ioctls = collections.defaultdict(collections.Counter)
        for name in sorted(glob.glob(os.path.join(directory, "t*.txt.xz"))):
            with lzma.open(name, "rt", errors="replace") as lines:
                for line in lines:
                    self.take(os.path.basename(name)[:2].upper(), line)

    def take(self, test, line):
        found = CALL.match(line)
        if not found:
            return  # "<... resumed>", a signal or an exit: counted where it began
        call, rest = NAMES.get(found[1], found[1]), found[2]
        self.calls[call][test] += 1
        error = re.search(r"= -1 (E\w+)", rest)
        if error:
            self.errors[call].add(error[1])
        if call in PATH_CALLS:
            path = re.search(r'"([^"]+)"', rest)
            if path and re.match(r"/(sys|proc|dev)\b", path[1]):
                shown = re.sub(r"^/proc/\d+", "/proc/<pid>", path[1])
                self.files[test].add((shown, call, error[1] if error else "ok"))
        request = re.match(r"\S+, (0x[0-9a-f]+)", rest) if call == "ioctl" else None
        if request:
            self.ioctls[int(request[1], 16)][test] += 1


def counts(row):
    return " ".join(f"{row[t]:6}" for t in TESTS)


def write(root, name, text):
    with open(os.path.join(root, name), "w") as out:
        out.write(text)
    print(name)


def musl_calls(root):
    text = open(os.path.join(root, "refs/linux-oracle/2026-12-19-b0-2-musl-syscalls.txt")).read()
    union = re.search(r"^## union\n(.+)$", text, re.M)
    return set(union[1].split())


def minikern_calls(root):
    """Names in the kernel's tables, and what stands behind each."""
    have = {}
    for name in glob.glob(os.path.join(root, "kernel/src/kernel/sys*.c")):
        for call, handler in re.findall(r'^\s+\{\w+, "(\w+)", (\w+)\},', open(name).read(), re.M):
            have[call] = (os.path.basename(name), handler)
    return have


def status(call, have):
    if call in ("exit", "exit_group") or call in have:
        source, handler = have.get(call, ("syscall.c", ""))
        return f"accepted, does nothing ({source})" if handler == "sys_ok" else f"yes ({source})"
    if call == "clone3":
        return "no: ENOSYS, and glibc and musl fall back to clone"
    return "**missing**"


def gap_table(traces, root):
    have, musl = minikern_calls(root), musl_calls(root)
    musl = {NAMES.get(c, c) for c in musl}
    rows = ["| syscall | needed by | status |", "|---|---|---|"]
    for call in sorted(set(traces.calls) | musl):
        who = [w for w, yes in (("Mesa, T1-T5 (glibc oracle)", call in traces.calls),
                                ("musl programs", call in musl)) if yes]
        rows.append(f"| `{call}` | {', '.join(who)} | {status(call, have)} |")
    return "\n".join(rows) + "\n"


def main():
    root = sys.argv[1]
    traces = Traces(os.path.join(root, "refs/linux-oracle/strace"))
    made = "# Made by tools/linux/trace_summary.py from refs/linux-oracle/strace (A8.1, 2026-12-18).\n"
    head = f"{'':24}" + " ".join(f"{t:>6}" for t in TESTS)
    write(root, "refs/linux-oracle/mesa-syscalls.txt", made + "# Mesa 26.3.2, the Vulkan loader, "
          "libdrm, glibc and the test together; calls per test, then the errors seen.\n" + head + "\n" +
          "".join(f"{c:24}{counts(traces.calls[c])}  {' '.join(sorted(traces.errors[c]))}".rstrip() + "\n"
                  for c in sorted(traces.calls)))
    write(root, "refs/linux-oracle/mesa-drm-ioctls.txt", made + head + "\n" +
          "".join(f"{DRM.get(r & 0xFF, hex(r)):24}{counts(n)}  {r:#010x}\n"
                  for r, n in sorted(traces.ioctls.items(), key=lambda i: i[0] & 0xFF) if r >> 8 & 0xFF == 0x64))
    write(root, "refs/linux-oracle/mesa-files.txt", made + "".join(
        f"\n## {t}\n" + "".join(f"{p}  {c} {r}\n" for p, c, r in sorted(traces.files[t])) for t in TESTS))
    write(root, "docs/gpu/syscall_gap.md", GAP_HEAD + gap_table(traces, root) + GAP_TAIL)


GAP_HEAD = """# System calls: what Mesa and musl use, and what minikern has (plan B0.3)

Made by `tools/linux/trace_summary.py`; run it again after adding a call. "Needed by Mesa" is the ladder T1-T5 on the
Linux oracle with Debian's glibc, so a few rows are glibc's own (`rseq`, `clone3`); on minikern the same Mesa runs on
musl. That a name is in the table says it exists, not that it is right: the contract tests in `tests/userland` say that.

"""
GAP_TAIL = """
Not used by any of it, so not needed for the GPU work: `eventfd2`, `timerfd_*`, `memfd_create`, `epoll_*`, SysV IPC,
PRIME descriptor passing.
"""

if __name__ == "__main__":
    main()
