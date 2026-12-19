#!/usr/bin/env bash
# tools/kdl against a kernel in QEMU, whose UART is a TCP port as the bridge
# makes the board's (plan K3.9, K3.12).
#
#   kdl_tool_qemu_test.sh <image> <program> <kdl> [<threadnames> <gothreadnames>]
#
# <program> is //tests/userland/kdlspin, as /init.
#   1. break-in, a hundred commands with the same answers, `cont`, and the
#      program counts on;
#   2. a forced panic: the dump names the function that faulted, and the
#      machine stays stopped;
#   3. a kernel hung with its lock held: the dump is taken all the same.
#   4. the names musl's and Go's threads gave themselves are in `threads`
#      (K1.6, //tests/userland/threadnames and gothreadnames).
set -euo pipefail

image="$1" program="$2" kdl="$(readlink -f "$3")"
tmp="${TEST_TMPDIR:-$(mktemp -d)}"
port=$((20000 + RANDOM % 20000))
out="$tmp/out"

fail() { echo "FAIL: $1" >&2; tail -30 "$out" >&2; exit 1; }

boot() {
    install -m 755 "$program" "$tmp/init"
    printf 'dummy\n0 0\nd--755 0 0\ninit ---755 0 0 %s\n$\n' "$tmp/init" > "$tmp/proto"
    dd if=/dev/zero of="$tmp/fs.img" bs=1M count=300 status=none
    mkfs.xfs -q -f -m crc=1,finobt=1,reflink=0,rmapbt=0,bigtime=0,inobtcount=0 \
        -i sparse=0,size=512,nrext64=0 -n ftype=1 -b size=4096 -p "$tmp/proto" "$tmp/fs.img"
    timeout 120 qemu-system-riscv64 -M virt -smp 4 -accel tcg,thread=multi -m 2G -display none \
        -chardev "socket,id=u,host=127.0.0.1,port=$port,server=on,wait=off,logfile=$tmp/console" \
        -serial chardev:u -monitor none -bios default -kernel "$image" \
        -drive "file=$tmp/fs.img,if=none,format=raw,id=nvm0" \
        -device nvme,serial=mkprog,drive=nvm0 \
        -append "console=sbi minikern.halt=poweroff minikern.init=1 $1" &
    qemu=$!
    for _ in $(seq 200); do
        grep -qa "$2" "$tmp/console" 2> /dev/null && return
        sleep 0.2
    done
    cp "$tmp/console" "$out"; fail "no \"$2\" on the console"
}
quit() { kill "$qemu" 2> /dev/null || true; wait "$qemu" 2> /dev/null || true; rm -f "$tmp/console"; }
trap quit EXIT
ask() { "$kdl" -uart "127.0.0.1:$port" "$@" > "$out" 2>&1; }
spins() { grep -ac '^spin: ' "$tmp/console"; }

boot "" "^spin: 2"
ask -run "help; threads; mem 0x80200000 1024; bt; irqs" -repeat 20 -cont || fail "a hundred commands: exit $?"
[ "$(grep -c '^mem at=' "$out")" -eq 64 ] || fail "lines of mem are missing"
before="$(spins)"; sleep 2
[ "$(spins)" -gt "$before" ] || fail "the program did not go on"
echo "ok a hundred commands, then cont"
quit

boot "minikern.kdltest=panic" "KDL: panic"
ask -dump || fail "the dump after a panic: exit $?"
grep -q '^bt n=[0-9]* pc=0x[0-9a-f]* at=kmain_high+' "$out" || fail "the dump does not name the function"
if ask -run "procs" -cont; then fail "a panicked machine went on"; fi
grep -q 'does not go on' "$out" || fail "why it stays stopped is not said"
echo "ok a panic"
quit

boot "minikern.testdev minikern.env=KDLSPIN=hang" "KLOCK STUCK"
ask -dump || fail "the dump of a hung kernel: exit $?"
grep -q '^harts_not_answering=' "$out" || fail "the hart that hangs is not named"
grep -q 'log text=.*KLOCK STUCK\|^thread tid=1 ' "$out" || fail "the dump says nothing of the hang"
echo "ok a hung kernel"
quit

# names <program> <name>...: the program as /init, and its threads' names.
names() {
    program="$1"; shift
    boot "" "^names: ready"
    ask -run threads -cont || fail "threads: exit $?"
    for name in "$@"; do
        grep -q "^thread tid=[0-9]* pid=1 name=\"$name\" " "$out" || fail "no thread is called $name"
    done
    quit
    echo "ok names: $*"
}
if [ $# -eq 5 ]; then
    names "$4" musl-main musl-reader musl-writer
    names "$5" go-reader go-writer
fi
echo PASS
