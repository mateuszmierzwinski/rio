#!/bin/sh
# Named shared areas on the board (plan X1.4): run as root on the board with
# areatest in /tmp and its SHA-256 as $1. Sets up three copies, the policy,
# runs every check, and takes the test's names away again.
set -u
H=$1
D=/usr/lib/rio/test/areas
mkdir -p $D
for f in areatest areareader notmember loose; do cp /tmp/areatest $D/$f; chmod 755 $D/$f; done
chmod 775 $D/loose # group-writable: anyone in the group could change it
P=/dev/area-policy
printf 'area test.shared size=64K rw=%s/areatest@sha256:%s ro=%s/areareader@sha256:%s ro=%s/loose\n' $D $H $D $H $D > $P
printf 'area test.badhash size=4K rw=%s/areatest@sha256:%s\n' $D 0000000000000000000000000000000000000000000000000000000000000000 > $P
printf 'area test.drop size=4K rw=%s/areatest\n' $D > $P
cat /proc/areas
$D/areatest rw test.shared
$D/areareader ro test.shared
$D/notmember deny test.shared
$D/loose deny test.shared
$D/areatest deny test.badhash
$D/areatest wake test.shared $D/areareader
$D/areatest past test.shared
$D/areatest policy-nobody
$D/areatest dropmapped test.drop
printf 'drop test.shared\n' > $P; printf 'drop test.badhash\n' > $P
cat /proc/areas
rm -rf $D
