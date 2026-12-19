#!/usr/bin/env bash
# A hardened kernel (--define=minikern_hardened=1, plan K3.11) in QEMU.
#
#   hardened_qemu_test.sh <hardened image>
#
#   1. the image holds no debugger command and no symbol table;
#   2. a panic names its cause, and not one address;
#   3. the break-in, sent to a running and to a panicked kernel, does nothing.
set -euo pipefail

image="$1"
tmp="${TEST_TMPDIR:-$(mktemp -d)}"
log="$tmp/console.log"

fail() { echo "FAIL: $1" >&2; tail -20 "$log" >&2; exit 1; }

names="$(nm "$image")"
grep -q ' kmain$' <<< "$names" || { echo "FAIL: not a kernel with symbols: $image" >&2; exit 1; }
! grep -E ' (cmd_[a-z]+|ksyms_entries)$' <<< "$names" || { echo "FAIL: the debugger is in the image" >&2; exit 1; }
echo "ok no commands, no symbol table"

mkfifo "$tmp/in"
timeout 25 qemu-system-riscv64 -M virt -smp 4 -m 2G -display none -serial stdio -monitor none \
    -bios default -kernel "$image" -append "console=sbi minikern.halt=poweroff minikern.kdltest=panic" \
    < "$tmp/in" > "$log" 2>&1 &
qemu=$!
trap 'kill "$qemu" 2> /dev/null || true' EXIT
exec 7> "$tmp/in"
for _ in $(seq 60); do
    grep -q 'PANIC: .*; stopped' "$log" && break
    printf '\x1d\x1dkdl' >&7
    sleep 0.3
done
grep -q 'PANIC: store page fault; stopped' "$log" || fail "no summary"
sleep 1
printf '\x1d\x1dkdl\rhelp\r' >&7
sleep 2
after="$(sed -n '/PANIC: unhandled/,$p' "$log" | tr -d '\0')"
! grep -qE '[0-9a-f]{12}|sepc|bt n=' <<< "$after" || fail "an address after the panic"
! grep -q 'KDL' "$log" || fail "the debugger answered"
echo "ok a panic says its cause only, and nobody gets in"
echo PASS
