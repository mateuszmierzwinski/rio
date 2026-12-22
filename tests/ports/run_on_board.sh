#!/bin/sh
# Message ports on the board (plan X1.3): run as root on the board with
# porttest in /tmp and its SHA-256 as $1. Sets up the copies and the policy,
# runs every check, and takes the test's names away again.
set -u
H=$1
D=/usr/lib/rio/test/ports
mkdir -p $D
for f in porttest portserver notmember; do cp /tmp/porttest $D/$f; chmod 755 $D/$f; done
P=/dev/area-policy
printf 'port test.port owner=%s/portserver@sha256:%s send=%s/porttest@sha256:%s\n' $D $H $D $H > $P
printf 'port test.nobody owner=/nonexistent/server\n' > $P
cat /proc/ports
$D/porttest private
$D/portserver serve test.port &
sleep 1
$D/porttest client test.port
wait
$D/notmember deny test.port
$D/porttest notowner test.port
$D/porttest deny test.nobody
printf 'drop test.port\n' > $P; printf 'drop test.nobody\n' > $P
$D/porttest dropped test.port
cat /proc/ports
rm -rf $D
