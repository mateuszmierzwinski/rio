#!/usr/bin/env bash
# The kernel debugger (plan K3.2, K3.3) in QEMU, driven as a host drives it:
# through the console's UART.
#
#   kdl_qemu_test.sh <image> <program>
#
# <program> is //tests/userland/kdlspin, as /init: it keeps every hart busy,
# counts, and says so twice a second. The three ways in, and the way out:
#   1. break-in: every other hart parks, commands answer in their frame, and
#      after `cont` the program counts on;
#   2. a driver's kdl_enter, through /dev/rio-test, and `cont`;
#   3. a panic: the prompt, and no `cont`;
#   4. the kernel hanging with its lock held: a hart that waits for the lock
#      reads the UART itself, and the one that hangs is named.
set -euo pipefail

image="$1"
program="$2"
tmp="${TEST_TMPDIR:-$(mktemp -d)}"
log="$tmp/console.log"

fail() { echo "FAIL: $1" >&2; tail -40 "$log" >&2; exit 1; }

# boot <kernel options>: starts QEMU with its UART on descriptor 7 and $log.
boot() {
    install -m 755 "$program" "$tmp/init"
    printf 'dummy\n0 0\nd--755 0 0\ninit ---755 0 0 %s\n$\n' "$tmp/init" > "$tmp/proto"
    dd if=/dev/zero of="$tmp/fs.img" bs=1M count=300 status=none
    mkfs.xfs -q -f -m crc=1,finobt=1,reflink=0,rmapbt=0,bigtime=0,inobtcount=0 \
        -i sparse=0,size=512,nrext64=0 -n ftype=1 -b size=4096 -p "$tmp/proto" "$tmp/fs.img"
    rm -f "$tmp/in"
    mkfifo "$tmp/in"
    : > "$log"
    timeout 90 qemu-system-riscv64 -M virt -smp 4 -accel tcg,thread=multi -m 2G -display none \
        -serial stdio -monitor none -bios default -kernel "$image" \
        -drive "file=$tmp/fs.img,if=none,format=raw,id=nvm0" \
        -device nvme,serial=mkprog,drive=nvm0 \
        -append "console=sbi minikern.halt=poweroff minikern.init=1 $1" \
        < "$tmp/in" > "$log" 2>&1 &
    qemu=$!
    exec 7> "$tmp/in"
}

quit() { exec 7>&-; kill "$qemu" 2> /dev/null || true; wait "$qemu" 2> /dev/null || true; }
trap quit EXIT

# expect <text> <seconds>: waits for it after what was already matched.
seen=0
expect() {
    local deadline=$((SECONDS + $2)) rest at
    while [ "$SECONDS" -lt "$deadline" ]; do
        rest="$(tail -c +$((seen + 1)) "$log" | tr -d '\r\0')"
        case "$rest" in
            *"$1"*)
                at="$(tail -c +$((seen + 1)) "$log" | grep -abo -m1 -F -- "$1" | head -1 | cut -d: -f1)"
                seen=$((seen + at + ${#1}))
                return 0 ;;
        esac
        sleep 0.2
    done
    fail "no \"$1\" within $2 s"
}

boot "minikern.testdev"
expect "spin: 3" 60
printf '\x1d\x1dkdl' >&7
expect "*** KDL: break-in" 5
expect "harts_parked=" 3
! tail -c +"$seen" "$log" | grep -q harts_not_answering || fail "a hart did not park"
stopped="$(grep -c '^spin: ' "$log")"
printf 'help\r' >&7
expect "KDL> help" 3
expect "command name=cont" 3
expect "KDL_END rc=0" 3
ask() { printf '%s\r' "$1" >&7; expect "KDL> $1" 3; expect "$2" 3; expect "KDL_END rc=${3:-0}" 3; }
ask threads 'thread tid=1 pid=1 name="init"'
ask "thread 1" "user x0=0x0 x1="
ask "thread 99999" "error=no-such-thread" 1
ask procs 'proc pid=1 ppid=0 name="init"'
ask irqs 'name="uart0_irq"'
ask irqs 'name="testirq"'
ask threads 'pid=0 name="testirq" state=blocked'
ask "bt 1099511627776" "at=kernel_thread_start+"
ask timers "clock now_us="
ask "dmesg 3" "aslr"
area="$(tr -d '\r\0' < "$log" | sed -n 's/.*spin: area \([0-9]*\)$/\1/p' | head -1)"
[ -n "$area" ] || fail "the program made no area"
ask areas "area id=$area name=\"test_area\" owner=1 bytes=12288 backed=12288 lock=full_lock"
ask areas 'name="test_dma" owner=0 bytes=8192 backed=8192 lock=contiguous'
ask areas "total live=2 waiting=0 bytes=20480"
ask "area $area" "holders=2 mapped=1 deleted=0"
ask "area $area" "run offset=0x0 phys=0x"
ask "area 99999" "error=no-such-area" 1
ask "mem 0x80200000 32" "mem at=0x80200010 w0=0x"
ask "mem 0x7000000000000000 8" "error=not-mapped" 1
ask "r 0x10000005 1" "reg at=0x10000005 value=0x"
ask "r 0x3" "error=bad-size-or-alignment" 1
ask "w 0x80200000 1" "error=usage" 1
# The UART's scratch register: it keeps what is written and does nothing.
ask "w ! 0x10000007 0x5a 1" "reg at=0x10000007 wrote=0x5a"
ask "r 0x10000007 1" "reg at=0x10000007 value=0x5a"
ask "w ! 0x10000007 0xa5 1" "reg at=0x10000007 wrote=0xa5"
ask "r 0x10000007 1" "reg at=0x10000007 value=0xa5"
ask "bt 1" "at=sched_"
ask bt "at=ktty_poll+"
ask "bt 99999" "error=no-such-thread" 1
ask "bt hart 77" "error=that-hart-is-not-parked" 1
for hart in 0 1 2 3; do printf 'bt hart %d\r' $hart >&7; expect "KDL_END rc=" 3; done
[ "$(tr -d '\r' < "$log" | grep -c 'at=kdl_stop_here+\|at=trap_entry+')" -ge 4 ] || fail "the parked harts have no calls"
! grep -q 'at=?' "$log" || fail "a call without a name"
# Every line of every answer is a record: names, then key=value.
bad="$(tr -d '\r\0' < "$log" | awk '/^KDL> /{on=1;next} /^KDL_END rc=-?[0-9]+$/{on=0;next} on' |
    grep -vE '^([a-z]+ )?(text=.*|[a-z0-9_]+=("[^"]*"|[^ "]+)( [a-z0-9_]+=("[^"]*"|[^ "]+))*)$' || true)"
[ -z "$bad" ] || fail "not a record: $(head -3 <<< "$bad")"
echo "ok commands"
printf 'nonsense 1 2\r' >&7
expect "KDL_END rc=127" 3
sleep 4 # longer than a wake may be late
[ "$(grep -c '^spin: ' "$log")" -eq "$stopped" ] || fail "the program went on while in KDL"
printf 'cont\r' >&7
expect "*** KDL: going on" 5
expect "spin: " 5
echo "ok break-in, commands, cont"

expect "spin: asks for the debugger" 30
expect "*** KDL: testdev" 5
printf 'cont\r' >&7
expect "spin: came back" 5
expect "spin: done" 30
wait "$qemu" || fail "qemu exited $?"
grep -qE '/init exited with 0 after ' "$log" || fail "the program did not end well"
! grep -q "KLOCK STUCK" "$log" || fail "the time in KDL was blamed on the lock"
! grep -q "past its deadline" "$log" || fail "the time in KDL was blamed on the scheduler"
echo "ok driver entry, and the program ended by itself"
exec 7>&-

seen=0
boot "minikern.kdltest=panic"
expect "PANIC" 30
expect "*** KDL: panic" 5
tr -d '\r' < "$log" | grep -q '^bt n=0 pc=0x[0-9a-f]* at=kmain_high+' || fail "the panic does not say where"
tr -d '\r' < "$log" | grep -q '^bt n=[1-9] pc=0x[0-9a-f]* at=kmain+' || fail "the panic does not say from where"
printf 'cont\r' >&7
expect "error=entered-on-a-panic" 3
printf 'help\r' >&7
expect "KDL_END rc=0" 3
echo "ok panic"
quit

seen=0
boot "minikern.testdev minikern.env=KDLSPIN=hang"
expect "spin: hangs the kernel" 60
expect "KLOCK STUCK" 10
printf '\x1d\x1dkdl' >&7
expect "*** KDL: break-in" 10
expect "harts_not_answering=" 5
printf 'help\r' >&7
expect "KDL_END rc=0" 3
echo "ok a hung kernel"
printf 'reboot\r' >&7
expect "OpenSBI v" 20
expect "minikern" 20
echo "ok reboot, from a hung kernel"
echo PASS
