#!/bin/sh
# build_cups_musl.sh — CUPS, cross-built against musl (plan E5.7).
#
#   tools/toolchain/build_cups_musl.sh            # the stage, if not yet built
#
# OpenPrinting CUPS 2.4 for the board: libcups and libcupsimage, the commands
# (lp, lpr, lpstat, lpq, cancel, lpadmin, lpinfo, ipptool, ...), and cupsd with
# its driverless path (the ipp backend, the "everywhere" model, CUPS's own
# raster filters). After build_userland_musl.sh (zlib comes from there). CUPS
# is Apache-2.0 with an exception that allows linking with GPL2/LGPL2 software;
# it is a third-party program built from a fetched source, and none of its code
# enters the repository. It is built unpatched: musl 1.2.6 has everything
# 2.4.21 asks for. (A patch, when one is needed, goes to patches/cups/<version>/
# under CUPS's licence, as Mesa's do.) docs/printing/cups-port.md says what is
# built and how the stage goes onto the board.
#
# Installed apart from the staging tree, into .cache/b5/cups-stage, laid out as
# the board's root (/usr, /etc/cups, /var/spool/cups, /var/cache/cups,
# /run/cups), binaries stripped. Its own record of what is built is there too
# (cups-stage/.stages): a stage that was deleted is built again.
#
# No TLS: the staging tree has no TLS library to build against, so ipps:// and
# https:// do not work (docs/printing/cups-port.md, "TLS"). No DNS-SD (no
# Avahi, no mDNSResponder): CUPS then builds no ippfind and no dnssd backend,
# and printers are named by address.
#
# Nothing CUPS's build makes is run here: the parts of it that run their own
# fresh programs (the web interface's help pages from the manual, the
# localisations, the unit tests) are not built (cups_dirs).
#
# The source is pinned by sha256. Checked when the pin was taken (2026-12-30):
# the digest GitHub publishes for the release's file (the releases API's
# "digest" field) is the same. Its signature (cups-2.4.21-source.tar.gz.sig,
# EdDSA, made 2026-12-08 by the key 7082 A0A5 0A2E 9264 0F38 80E0 E452 2DCC
# 9B24 6FF7) was NOT verified: that key is not on this machine.
set -eu

me=build_cups_musl
cups=2.4.21

pins() {
	cat <<'PINS'
cups-2.4.21-source.tar.gz 7ec48cf2a818266a31f8c38cb4c986c689f7776605de83b352a55e7281bea70f https://github.com/OpenPrinting/cups/releases/download/v2.4.21/cups-2.4.21-source.tar.gz
PINS
}

# shellcheck source=tools/toolchain/musl_cross_common.sh
. "$(dirname "$0")/musl_cross_common.sh"

cups_stage="$base/cups-stage"

# The stage keeps its own record, so that deleting it means building it again
# (run_stages asks these two).
have() { grep -qx "stage $1 $2" "$cups_stage/.stages" 2>/dev/null; }
done_stage() { echo "stage $1 $2" >> "$cups_stage/.stages"; }

# What is switched off, each by name: no D-Bus, PAM, Kerberos, libusb, POSIX
# ACLs, TCP wrappers or libpaper; no DNS-SD (Avahi); no TLS; no systemd,
# launchd or upstart, and no rc script of CUPS's (RIO's service is OpenRC's);
# no web interface, no browsing, no unit tests, no debug build.
cups_off="--disable-dbus --disable-pam --disable-gssapi --disable-libusb --disable-acl --disable-tcp-wrappers
	--disable-libpaper --with-dnssd=no --with-tls=no --with-ondemand=no --with-systemd=no --with-rcdir=no
	--with-container=none --disable-webif --disable-browsing --disable-unit-tests --disable-debug
	--disable-static"

# Where things are on the board, and who cupsd is: its helpers run as lp:lp,
# root's group administers.
cups_where="--prefix=/usr --exec-prefix=/usr --libdir=/usr/lib --sysconfdir=/etc --localstatedir=/var
	--with-rundir=/run/cups --with-cachedir=/var/cache/cups --with-logdir=/var/log/cups
	--with-domainsocket=/run/cups/cups.sock --with-pkgconfpath=/usr/lib/pkgconfig --with-docdir=/usr/share/cups/doc
	--with-cups-user=lp --with-cups-group=lp --with-system-groups=root --with-languages=none
	--with-components=all"

# The directories of CUPS that are built, in its own order. Left out: cgi-bin,
# templates and doc (the web interface), desktop (a menu entry), locale (the
# message catalogues: English is compiled in) and man (the manual, and
# mantohtml, which the build would run).
cups_dirs="tools filter backend berkeley monitor notifier ppdc scheduler systemv conf data examples"

# cups_make runs CUPS's make over cups_dirs. Its install would strip with the
# build machine's strip (install -s): strip_stage does it instead.
cups_make() {
	make BUILDDIRS="$cups_dirs" INSTALL_BIN="install -c -m 755" INSTALL_LIB="install -c -m 755" "$@"
}

# strip_stage strips every ELF file of the stage with the target's strip.
strip_stage() {
	find "$cups_stage" -type f | while read -r f; do
		case "$(file -b "$f")" in ELF*) chmod u+w "$f"; "$host-strip" --strip-unneeded "$f" || fail "strip $f" ;; esac
	done
}

build_cups() {
	unpack "cups-$cups-source.tar.gz" cups
	# shellcheck disable=SC2086 # the options are words
	./configure --host=$host --build="$(gcc -dumpmachine)" $cups_where $cups_off \
		--with-optim="-O2 -mcpu=sifive-u74" CC="$host-gcc --sysroot=$staging" CXX="$host-g++ --sysroot=$staging" \
		AR="$host-ar" RANLIB="$host-ranlib" \
		> configure.log 2>&1 || { tail -20 configure.log; fail "cups configure"; }
	cups_make -j "$jobs" all > build.log 2>&1 || { grep -E 'error|undefined|\*\*\*' build.log | head -20; fail "cups build"; }
	rm -rf "$cups_stage"
	cups_make install BUILDROOT="$cups_stage" > install.log 2>&1 || { tail -20 install.log; fail "cups install"; }
	mkdir -p "$cups_stage/run/cups" "$cups_stage/var/log/cups"
	strip_stage
}

# What the stage must hold: a missing one fails the script.
cups_programs="usr/bin/lp usr/bin/lpr usr/bin/lpq usr/bin/lprm usr/bin/lpstat usr/bin/cancel usr/bin/lpoptions
	usr/bin/ipptool usr/bin/ippeveprinter usr/sbin/cupsd usr/sbin/lpadmin usr/sbin/lpinfo
	usr/sbin/cupsenable usr/sbin/cupsaccept usr/sbin/cupsctl usr/sbin/cupsfilter
	usr/lib/cups/backend/ipp usr/lib/cups/backend/socket usr/lib/cups/backend/lpd
	usr/lib/cups/filter/rastertopwg usr/lib/cups/filter/pstops usr/lib/cups/filter/gziptoany
	usr/lib/cups/daemon/cups-driverd usr/lib/cups/daemon/cups-deviced usr/lib/cups/daemon/cups-exec"
cups_libraries="usr/lib/libcups.so.2 usr/lib/libcupsimage.so.2"
cups_data="etc/cups/cupsd.conf etc/cups/cups-files.conf usr/share/cups/mime/mime.types usr/share/cups/mime/mime.convs
	usr/share/cups/ipptool/get-printer-attributes.test usr/share/cups/ipptool/print-job.test"
cups_directories="var/spool/cups var/cache/cups run/cups var/log/cups"

# needed lists a file's NEEDED libraries.
needed() { "$host-readelf" -d "$1" | sed -n 's/.*NEEDED.*\[\(.*\)\]/\1/p'; }

# check_elf verifies one staged file is RISC-V and that every library it needs
# is in the stage, the staging tree or the toolchain (musl, libstdc++, libgcc).
check_elf() {
	for need in $(needed "$cups_stage/$1"); do
		[ -e "$cups_stage/usr/lib/$need" ] || [ -e "$staging/usr/lib/$need" ] || [ -e "$tc/$host/lib/$need" ] ||
			fail "$1 needs $need, which is nowhere"
	done
	log "$1 needs: $(needed "$cups_stage/$1" | paste -sd' ')"
}

# check_cups verifies everything this script says it builds is in the stage:
# programs RISC-V and linked against musl's loader, libraries RISC-V shared
# objects, the data files and the directories.
check_cups() {
	for f in $cups_programs; do
		[ -e "$cups_stage/$f" ] || fail "$f was not built"
		kind=$(file -bL "$cups_stage/$f")
		case "$kind" in *"RISC-V"*"interpreter /lib/ld-musl-riscv64"*", stripped"*) ;; *) fail "$f: $kind" ;; esac
		check_elf "$f"
	done
	for f in $cups_libraries; do
		[ -e "$cups_stage/$f" ] || fail "$f was not built"
		kind=$(file -bL "$cups_stage/$f")
		case "$kind" in *"shared object"*"RISC-V"*", stripped"*) ;; *) fail "$f: $kind" ;; esac
		check_elf "$f"
	done
	for f in $cups_data; do [ -s "$cups_stage/$f" ] || fail "$f is not in the stage"; done
	for d in $cups_directories; do [ -d "$cups_stage/$d" ] || fail "$d is not in the stage"; done
	others=$(find "$cups_stage" -type f -exec file {} + | grep ELF | grep -vc 'RISC-V' || true)
	[ "$others" = 0 ] || fail "$others ELF files of the stage are not RISC-V"
}

[ -e "$staging/usr/lib/libz.so" ] || fail "no zlib in $staging: run tools/toolchain/build_userland_musl.sh"
fetch_and_check
mkdir -p "$work"
# Changed options or directories are a new stage.
cups_hash=$(echo "$cups_where $cups_off $cups_dirs" | sha256sum | cut -c1-12)
run_stages "cups:$cups-rio-$cups_hash"
check_cups
log "stage: $cups_stage"
