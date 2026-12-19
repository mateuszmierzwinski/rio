# tests/userland/dri (static musl binary) under strace -f -v -X raw -s 4096 -xx -e trace=ioctl on the Linux oracle:
# 7.3.9 + 0001-0009, the board's BXE-4-32, 2026-12-19; the kernel, driver and firmware of ../regs/manifest.json. 163 of
# 163 checks passed there, with DRITRACE=1, which leaves the leak check out (166 with it). It is the reference for
# minikern's own recording (refs/minikern/2026-12-19-dri-test.trace): the same 117 requests, the same answers.
#   python3 tools/linux/ioctl_diff.py refs/linux-oracle/dri/dri_test.strace <trace>
