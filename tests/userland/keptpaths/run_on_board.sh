#!/bin/sh
# What is kept of a path must never be stale, nor one process's answer another's.
r=ok; bad() { r="BAD: $1"; echo "BAD: $1"; }
D=/root/kepttest; mkdir -p $D/a $D/b; cd $D
echo one > f; cat f >/dev/null; cat f >/dev/null
echo two > g; mv g f; [ "$(cat $D/f)" = two ] || bad "contents after a rename over"
rm f; cat $D/f 2>/dev/null && bad "opened after removal"
echo three > f; [ "$(cat $D/f)" = three ] || bad "contents after made again"
echo AAA > a/x; echo BBBBBB > b/x
ln -s a l; cat $D/l/x >/dev/null; [ "$(cat $D/l/x)" = AAA ] || bad "through link to a"
rm l; ln -s b l; [ "$(cat $D/l/x)" = BBBBBB ] || bad "through link retargeted to b"
ls -l $D/l/x | grep -q " 7 " || bad "stat through retargeted link: $(ls -l $D/l/x)"
# a link into /proc leads each process somewhere else: nothing reached through one may be kept
ln -s /proc/self/exe pc
n0=$(grep opens_from /proc/trapcost | cut -d" " -f2); s0=$(grep stats_answered /proc/trapcost | cut -d" " -f2)
i=0; while [ $i -lt 300 ]; do cat $D/pc >/dev/null; [ -e $D/pc ]; i=$((i+1)); done
n1=$(grep opens_from /proc/trapcost | cut -d" " -f2); s1=$(grep stats_answered /proc/trapcost | cut -d" " -f2)
i=0; while [ $i -lt 300 ]; do cat $D/a/x >/dev/null; [ -e $D/a/x ]; i=$((i+1)); done
n2=$(grep opens_from /proc/trapcost | cut -d" " -f2); s2=$(grep stats_answered /proc/trapcost | cut -d" " -f2)
# the shell stats other paths each turn, the same in both loops: the plain loop must show 300 more of each
[ $((n1-n0)) -lt 150 ] || bad "opens through a link into /proc were kept: $((n1-n0))"
[ $((n2-n1)) -ge 250 ] || bad "plain opens were not answered from memory: $((n2-n1))"
[ $(((s2-s1)-(s1-s0))) -ge 250 ] || bad "stats through a link into /proc were kept: $((s1-s0)) against $((s2-s1))"
echo "through /proc: $((n1-n0)) opens, $((s1-s0)) stats from memory; plain: $((n2-n1)) opens, $((s2-s1)) stats"
# append seen by a later open and stat
echo more >> $D/a/x; [ "$(wc -c < $D/a/x)" = 9 ] || bad "append"
# a directory is no plain file; a device opens as a device
cat $D/a 2>/dev/null && bad "directory read as a file"
head -c 4 /dev/zero | wc -c | grep -q 4 || bad "device"
cat /proc/uptime >/dev/null || bad "proc file"
cd /; rm $D/pc $D/l $D/a/x $D/b/x $D/f; rmdir $D/a $D/b $D
echo "kept paths: $r"
