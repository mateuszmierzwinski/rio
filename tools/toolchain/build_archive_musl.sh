#!/bin/sh
# build_archive_musl.sh — the archive tools, cross-built against musl.
#
#   tools/toolchain/build_archive_musl.sh         # the stage and its proof, if not yet built
#
# "Zip/7zip/tar/bz/gz/xz/lzma archive support" (the operator's words): XZ Utils
# (liblzma and xz), bzip2 (libbz2 and bzip2) and libarchive (bsdtar, bsdunzip,
# bsdcat), for the board. After build_userland_musl.sh: zlib and zstd come from
# its staging tree. All three are third-party programs built from fetched
# sources; none of their code enters the repository. docs/archives/archive-port.md
# says what is built, under which licences, and how the stage goes onto the board.
#
# Two builds of the same sources with the same options:
#   .cache/b5/archive-stage   for the board: usr/bin/{bsdtar,bsdunzip,bsdcat,xz,bzip2},
#                             each one static file, stripped, -O2 -mcpu=sifive-u74;
#                             four small POSIX sh wrappers (gzip, gunzip, zip, 7z);
#                             the licence texts in usr/share/licenses
#   .cache/b5/archive-host    for this machine, throwaway: it is what the proof runs,
#                             because nothing built for RISC-V can run here without
#                             qemu-riscv64 (used as well when it is installed)
# Each keeps its own record of what is built (.stages), so a deleted one is
# built again.
#
# The run ends with checks that fail it: the board's tools are static stripped
# RISC-V files and nothing else is in the stage; the host build creates and
# reads back every kind of archive (zip, 7z, tar, tar.gz, tar.bz2, tar.xz,
# tar.lzma, and tar.zst when zstd linked) byte for byte; and three hostile
# archives (a "../" name, an absolute name, a file through a symlink that
# points outside) put nothing outside the folder they are extracted in. The
# transcript is .cache/b5/archive-host/proof/proof.log.
#
# Not staged, on purpose: xz's scripts (xzgrep, xzdiff, xzless, xzmore: GPL-2+),
# its lzmainfo, xzdec and lzmadec, bsdcpio, and every library and header (the
# tools are static; nothing on the board links them).
#
# The sources are pinned by sha256. Checked when the pins were taken
# (2026-12-30): xz's and libarchive's digests equal the ones GitHub publishes
# for the release files (the releases API's "digest" field); bzip2's file has
# the sha512 that sourceware.org lists beside it (sha512.sum). The signatures
# were NOT verified: none of the three keys is on this machine.
#   xz-5.8.5.tar.gz.sig            RSA 3690 C240 CE51 B467 0D30  AD1C 38EE 757D 6918 4620
#   bzip2-1.0.8.tar.gz.sig         RSA 1276 8A96 7959 9010 7A0D  2FDF FC57 E3CC ACD9 9A78
#   libarchive-3.8.12.tar.gz.asc   RSA 659C 84C0 E23E A1FA 97E0  B58C C040 B508 D63D 2B36
# XZ Utils 5.6.0 and 5.6.1 carried the 2024 backdoor (CVE-2024-3094); 5.8.5 is
# neither (the document says why it is clear of it).
set -eu

me=build_archive_musl
xz=5.8.5
bzip2=1.0.8
libarchive=3.8.12

pins() {
	cat <<'PINS'
xz-5.8.5.tar.gz 7393bd41ebac79c9817547f27b599a55db5574978f5902453f5a9e6665fec789 https://github.com/tukaani-project/xz/releases/download/v5.8.5/xz-5.8.5.tar.gz
bzip2-1.0.8.tar.gz ab5a03176ee106d3f0fa90e381da478ddae405918153cca248e682cd0c4a2269 https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz
libarchive-3.8.12.tar.gz 6f7a14d9988277aa115ef9b6c83a4aaae8e0ff0aa5861ed1e743dbd81f4d7454 https://github.com/libarchive/libarchive/releases/download/v3.8.12/libarchive-3.8.12.tar.gz
PINS
}

# shellcheck source=tools/toolchain/musl_cross_common.sh
. "$(dirname "$0")/musl_cross_common.sh"

archive_stage="$base/archive-stage"
archive_host="$base/archive-host"
tools="bsdtar bsdunzip bsdcat xz bzip2"
wrappers="gzip gunzip zip 7z"

# Each build keeps its own record (run_stages asks these two); `record` is set
# by for_board and for_host.
have() { grep -qx "stage $1 $2" "$record" 2>/dev/null; }
done_stage() { echo "stage $1 $2" >> "$record"; }

# xz: the library and the one program. No shared library, no translations, no
# manual. --disable-scripts leaves out xzgrep, xzdiff, xzless and xzmore (GPL).
# No xzdec, lzmadec or lzmainfo; no links (the document lists the names). No
# sandbox: xz would use Linux's Landlock, which minikern does not have, and a
# call that the kernel answers in its own way is one unknown more.
xz_opts="--disable-shared --enable-static --disable-nls --disable-doc --disable-scripts --disable-xzdec
	--disable-lzmadec --disable-lzmainfo --disable-lzma-links --enable-sandbox=no"

# libarchive: static, the three programs, no bsdcpio. zlib, libbz2, liblzma and
# zstd are in; switched off, each by name: POSIX ACLs and extended attributes;
# OpenSSL, Nettle, mbed TLS and Windows CNG (so no AES: encrypted 7z and
# WinZip-AES zip entries cannot be read); libb2 (libarchive's own BLAKE2 is
# used); lz4 and lzo2; libxml2, expat and the other XML readers (so no xar);
# libiconv (the C library's own iconv is used). Regular expressions are the C
# library's.
la_opts="--disable-shared --enable-static --enable-bsdtar=static --enable-bsdcat=static --enable-bsdunzip=static
	--disable-bsdcpio --disable-acl --disable-xattr --disable-rpath --enable-posix-regex-lib=libc
	--with-zlib --with-bz2lib --with-lzma --with-zstd --without-libiconv-prefix
	--without-openssl --without-nettle --without-mbedtls --without-cng --without-libb2 --without-lz4 --without-lzo2
	--without-xml2 --without-expat --without-xmllite --without-bsdxml"

# for_board sets what the three builds share for the board: one static file per
# tool (as the desktop programs are linked), zlib and zstd from the staging tree.
# "--static" and not "-static": libtool keeps the second for itself and links
# the program dynamically; the first it hands to gcc untouched.
for_board() {
	work="$base/build/archive-board"
	dep="$work/dep"
	bin="$archive_stage/usr/bin"
	record="$archive_stage/.stages"
	cc="$host-gcc --sysroot=$staging --static"
	cross="--host=$host --build=$(gcc -dumpmachine)"
	opt="-O2 -mcpu=sifive-u74"
	ar="$host-ar"
	ranlib="$host-ranlib"
	strip="$host-strip"
}

# for_host sets the same for this machine: its own compiler, its zlib and zstd
# (shared: there are no static ones here), liblzma and libbz2 from this build.
for_host() {
	work="$archive_host/build"
	dep="$archive_host/dep"
	bin="$archive_host/bin"
	record="$archive_host/.stages"
	cc=gcc
	cross=
	opt=-O2
	ar=ar
	ranlib=ranlib
	strip=strip
}

# quiet runs one build step with its output in a log, and shows the log's
# errors when the step fails.
quiet() {
	step=$1
	shift
	"$@" > "$step.log" 2>&1 || { grep -E 'error|undefined|\*\*\*' "$step.log" | head -20; tail -5 "$step.log"; fail "$step ($PWD)"; }
}

# put_tool copies one built program to the bin directory and strips it.
put_tool() {
	mkdir -p "$bin"
	cp "$1" "$bin/$(basename "$1")"
	"$strip" --strip-all "$bin/$(basename "$1")" || fail "strip $1"
}

build_xz() {
	unpack "xz-$xz.tar.gz" xz
	# shellcheck disable=SC2086 # the options are words
	quiet configure ./configure $cross --prefix="$dep" $xz_opts CC="$cc" CFLAGS="$opt" AR="$ar" RANLIB="$ranlib"
	quiet build make -j "$jobs"
	quiet install make install
	put_tool "$dep/bin/xz"
}

# bzip2's Makefile runs the fresh program as a test in its default target: only
# the library and the program are asked for.
build_bzip2() {
	unpack "bzip2-$bzip2.tar.gz" bzip2
	quiet build make -j "$jobs" CC="$cc" AR="$ar" RANLIB="$ranlib" \
		CFLAGS="$opt -Wall -Winline -D_FILE_OFFSET_BITS=64" libbz2.a bzip2
	mkdir -p "$dep/include" "$dep/lib"
	cp bzlib.h "$dep/include/"
	cp libbz2.a "$dep/lib/"
	put_tool bzip2
}

# with_library fails unless libarchive's configure found the named library;
# without this a missing one would only make a kind of archive unreadable.
with_library() { grep -q "^#define HAVE_$1 1" config.h || fail "libarchive was configured without $1"; }

build_libarchive() {
	unpack "libarchive-$libarchive.tar.gz" libarchive
	# shellcheck disable=SC2086 # the options are words
	quiet configure ./configure $cross --prefix="$dep" $la_opts CC="$cc" CFLAGS="$opt" AR="$ar" RANLIB="$ranlib" \
		CPPFLAGS="-I$dep/include" LDFLAGS="-L$dep/lib" PKG_CONFIG=false
	for lib in LIBZ LIBBZ2 LIBLZMA LIBZSTD; do with_library "$lib"; done
	quiet build make -j "$jobs"
	quiet install make install
	for tool in bsdtar bsdunzip bsdcat; do put_tool "$dep/bin/$tool"; done
}

# build_tools builds the three in the order they need each other. A build that
# starts over starts from an empty bin directory.
build_tools() {
	rm -rf "$bin" "$dep"
	(build_xz)
	(build_bzip2)
	(build_libarchive)
}

# The board's stage: the tools and the licence texts (the wrappers are written
# on every run, after the stages).
build_board() {
	rm -rf "$archive_stage"
	build_tools
	stage_licences
}

build_hosttools() { build_tools; }

# stage_licences puts each project's licence texts beside the tools: a binary
# is redistributed with them (libarchive's and bzip2's licences ask for it).
stage_licences() {
	lic="$archive_stage/usr/share/licenses"
	mkdir -p "$lic/xz" "$lic/bzip2" "$lic/libarchive"
	cp "$work/xz/COPYING" "$work/xz/COPYING.0BSD" "$lic/xz/"
	cp "$work/bzip2/LICENSE" "$lic/bzip2/"
	cp "$work/libarchive/COPYING" "$lic/libarchive/"
}

# ---- the wrappers: the names people type that no program here answers to ----
#
# gzip and gunzip (bsdtar writes a bare .gz, bsdcat reads one), zip and 7z (a
# new archive, a listing, a test, an unpacking). POSIX sh for the board's
# /bin/sh; every expansion quoted, no eval, and a name that begins with "-" or
# "@" (bsdtar reads "@file" as an archive to copy from) is never handed over
# bare. What each does not offer is in its first lines.

write_gzip() {
	cat > "$1/gzip" <<'WRAPPER'
#!/bin/sh
# gzip — RIO's wrapper over bsdtar and bsdcat (docs/archives/archive-port.md).
#   gzip [-k] [-1..-9] FILE...      FILE becomes FILE.gz; FILE is removed unless -k
#   gzip -d [-k] [-c] FILE.gz...    as gunzip: FILE.gz becomes FILE, or goes to standard output (-c)
#   gzip -d                         standard input unpacked to standard output
# Not offered: packing standard input or packing to standard output (bsdtar
# pads what it writes to a pipe), -r, -l, -t, -f. An existing file is never
# overwritten. Unpacking is bsdcat's: it also unpacks bz2, xz, lzma and zst
# under a .gz name, and passes through what is not packed at all.
set -eu
unpack=0
keep=0
stdout=0
level=6
die() {
	echo "gzip: $*" >&2
	exit 2
}
while [ $# -gt 0 ]; do
	case "$1" in
	--) shift; break ;;
	-d) unpack=1 ;;
	-k) keep=1 ;;
	-c) stdout=1 ;;
	-dc | -cd) unpack=1; stdout=1 ;;
	-[1-9]) level=${1#-} ;;
	-?*) die "option $1 is not offered" ;;
	*) break ;;
	esac
	shift
done
pack_one() {
	[ -f "$in" ] && [ ! -L "$in" ] || die "$1: not a regular file"
	[ ! -e "$in.gz" ] || die "$1.gz exists"
	bsdtar -cPf "$in.gz" --format=raw --gzip --options "gzip:compression-level=$level" "$in" || {
		rm -f "$in.gz"
		die "$1: not packed"
	}
	[ "$keep" = 1 ] || rm -f "$in"
}
unpack_one() {
	case "$in" in
	*.gz) out=${in%.gz} ;;
	*.tgz) out=${in%.tgz}.tar ;;
	*) die "$1: no .gz ending" ;;
	esac
	[ -f "$in" ] || die "$1: no such file"
	if [ "$stdout" = 1 ]; then
		bsdcat "$in" || die "$1: not unpacked"
		return 0
	fi
	[ ! -e "$out" ] || die "$out exists"
	bsdcat "$in" > "$out" || {
		rm -f "$out"
		die "$1: not unpacked"
	}
	[ "$keep" = 1 ] || rm -f "$in"
}
if [ $# = 0 ]; then
	[ "$unpack" = 1 ] || die "packing standard input is not offered: name a file"
	exec bsdcat
fi
[ "$stdout" = 0 ] || [ "$unpack" = 1 ] || die "packing to standard output is not offered"
for file in "$@"; do
	case "$file" in
	/*) in=$file ;;
	*) in=./$file ;;
	esac
	if [ "$unpack" = 1 ]; then unpack_one "$file"; else pack_one "$file"; fi
done
WRAPPER
}

write_gunzip() {
	cat > "$1/gunzip" <<'WRAPPER'
#!/bin/sh
# gunzip — "gzip -d" (RIO's wrapper: see gzip beside this file).
exec gzip -d "$@"
WRAPPER
}

write_zip() {
	cat > "$1/zip" <<'WRAPPER'
#!/bin/sh
# zip — a new zip archive, written by bsdtar (docs/archives/archive-port.md).
#   zip [-r] [-q] ARCHIVE[.zip] PATH...
# -r takes a directory with what is in it; without it a directory is stored
# alone, as Info-ZIP's zip does. -q is accepted (nothing is printed anyway).
# Not offered: adding to or changing an archive that exists, passwords (this
# build has no AES), any other option of Info-ZIP's.
set -eu
recurse=0
die() {
	echo "zip: $*" >&2
	exit 2
}
while [ $# -gt 0 ]; do
	case "$1" in
	-r) recurse=1 ;;
	-q) ;;
	-?*) die "option $1 is not offered" ;;
	*) break ;;
	esac
	shift
done
[ $# -ge 2 ] || die "usage: zip [-r] ARCHIVE.zip PATH..."
out=$1
shift
case "$out" in
*.zip) ;;
*) out=$out.zip ;;
esac
case "$out" in
/*) ;;
*) out=./$out ;;
esac
[ ! -e "$out" ] || die "$out exists: changing an archive is not offered"
for path in "$@"; do
	case "$path" in
	-* | @*) die "$path: write it as ./$path" ;;
	esac
done
if [ "$recurse" = 1 ]; then
	bsdtar -cf "$out" --format=zip "$@" || { rm -f "$out"; die "$out: not written"; }
else
	bsdtar -cnf "$out" --format=zip "$@" || { rm -f "$out"; die "$out: not written"; }
fi
WRAPPER
}

write_7z() {
	cat > "$1/7z" <<'WRAPPER'
#!/bin/sh
# 7z — four everyday commands of 7-Zip, done by bsdtar (docs/archives/archive-port.md).
#   7z a ARCHIVE PATH...     a new archive; its kind from the ending (.7z, .zip, .tar.xz, ...)
#   7z l ARCHIVE             list it
#   7z t ARCHIVE             read all of it, which checks its checksums
#   7z x ARCHIVE [-oDIR]     unpack into DIR (made if missing; "." when not given),
#                            owners and setuid bits not restored
# Not offered: changing an archive that exists, passwords (this build has no
# AES), 7-Zip's switches other than -o.
set -eu
die() {
	echo "7z: $*" >&2
	exit 2
}
[ $# -ge 2 ] || die "usage: 7z a|l|t|x ARCHIVE [PATH... | -oDIR]"
command=$1
archive=$2
shift 2
case "$archive" in
/*) ;;
*) archive=./$archive ;;
esac
case "$command" in
a)
	[ $# -ge 1 ] || die "a: nothing to pack"
	[ ! -e "$archive" ] || die "$archive exists: changing an archive is not offered"
	for path in "$@"; do
		case "$path" in
		-* | @*) die "$path: write it as ./$path" ;;
		esac
	done
	bsdtar -a -cf "$archive" "$@" || { rm -f "$archive"; die "$archive: not written"; }
	;;
l)
	[ $# = 0 ] || die "l: only the archive's name"
	exec bsdtar -tvf "$archive"
	;;
t)
	[ $# = 0 ] || die "t: only the archive's name"
	bsdtar -xOf "$archive" > /dev/null || die "$archive: damaged, or of a kind this build does not read"
	echo "Everything is Ok"
	;;
x)
	dir=.
	for option in "$@"; do
		case "$option" in
		-o?*) dir=${option#-o} ;;
		*) die "x: $option is not offered (only -oDIR; everything is unpacked)" ;;
		esac
	done
	case "$dir" in
	/*) ;;
	*) dir=./$dir ;;
	esac
	mkdir -p "$dir"
	exec bsdtar -xf "$archive" -C "$dir" --no-same-owner --no-same-permissions
	;;
*) die "command $command is not offered (a, l, t, x)" ;;
esac
WRAPPER
}

# write_wrappers writes the four into a bin directory.
write_wrappers() {
	for wrapper in $wrappers; do
		"write_$wrapper" "$1"
		chmod 755 "$1/$wrapper"
	done
}

# ---- the checks ----

# check_board verifies the stage: each tool one static, stripped RISC-V file
# that needs no library and no loader; the wrappers; the licence texts; and
# nothing else in usr/bin (none of xz's GPL scripts, no stray program).
check_board() {
	for tool in $tools; do
		file="$archive_stage/usr/bin/$tool"
		[ -f "$file" ] || fail "$tool was not built"
		kind=$(file -b "$file")
		case "$kind" in *"RISC-V"*"statically linked"*", stripped"*) ;; *) fail "$tool: $kind" ;; esac
		[ -z "$("$host-readelf" -dl "$file" | grep -E 'NEEDED|INTERP' || true)" ] || fail "$tool needs a library or a loader"
		log "$tool: $(wc -c < "$file") bytes, RISC-V, static, stripped"
	done
	for wrapper in $wrappers; do
		[ "$(head -n 1 "$archive_stage/usr/bin/$wrapper")" = '#!/bin/sh' ] || fail "$wrapper is not a sh script"
	done
	staged=$(find "$archive_stage/usr/bin" -mindepth 1 | sed 's|.*/||' | sort | paste -sd' ')
	[ "$staged" = "$(printf '%s\n' $tools $wrappers | sort | paste -sd' ')" ] || fail "usr/bin of the stage holds: $staged"
	for text in xz/COPYING xz/COPYING.0BSD bzip2/LICENSE libarchive/COPYING; do
		[ -s "$archive_stage/usr/share/licenses/$text" ] || fail "licence text $text is not in the stage"
	done
}

# check_hosttools verifies the host build is this script's and not the
# machine's: these versions, and no liblzma or libbz2 taken from the system.
check_hosttools() {
	version=$("$archive_host/bin/bsdtar" --version)
	case "$version" in *"libarchive $libarchive"*"liblzma/$xz"*"bz2lib/$bzip2"*"libzstd/"*) ;; *) fail "host bsdtar is: $version" ;; esac
	borrowed=$(ldd "$archive_host/bin/bsdtar" | grep -E 'liblzma|libbz2|libarchive|libcrypto|libxml2|libacl' || true)
	[ -z "$borrowed" ] || fail "host bsdtar borrows: $borrowed"
}

# The proof runs the host build's tools (proof_host), or the board's under
# qemu-riscv64 (proof_board): `t` runs one tool of whichever is set.
proof_host() {
	emu=
	pbin="$archive_host/bin"
	proof="$archive_host/proof"
}
proof_board() {
	emu=qemu-riscv64
	pbin="$archive_stage/usr/bin"
	proof="$archive_host/proof-board"
}
t() {
	tool=$1
	shift
	# shellcheck disable=SC2086 # empty, or the emulator's name
	$emu "$pbin/$tool" "$@"
}

# say writes one line of the transcript, and shows it.
say() { echo "$*" | tee -a "$proof/proof.log"; }

# make_tree generates the small tree every archive is made from: names with a
# space and with letters outside ASCII, an empty file, an empty directory, a
# symbolic link, text that packs well and bytes that do not.
make_tree() {
	mkdir -p "$1/sub dir/deep" "$1/empty dir"
	printf 'hello\n' > "$1/plain.txt"
	: > "$1/empty"
	printf 'a name with spaces\n' > "$1/sub dir/a file.txt"
	printf 'not ASCII\n' > "$1/sub dir/zażółć gęślą jaźń.txt"
	seq 1 40000 > "$1/sub dir/deep/numbers.txt"
	head -c 70000 "$src/bzip2-$bzip2.tar.gz" > "$1/sub dir/packed.bin"
	ln -s plain.txt "$1/link"
}

# The kinds the build must write and read back: the ending, where its
# signature is in the file, and the signature (hex).
kinds() {
	cat <<'KINDS'
zip 0 504b0304
7z 0 377abcaf271c
tar 257 7573746172
tar.gz 0 1f8b08
tar.bz2 0 425a68
tar.xz 0 fd377a585a00
tar.lzma 0 5d0000
tar.zst 0 28b52ffd
KINDS
}

# signature prints the bytes of file $1 at offset $2 that should be $3.
signature() { od -An -tx1 -j "$2" -N "$((${#3} / 2))" "$1" | tr -d ' \n'; }

# The listing a desktop program is told to use (the document, "a").
list_entries() { t bsdtar -cf - --format=mtree --options='!all,type,size,time,link' "@$1" | grep -vc '^#'; }

# prove_kind writes the tree as one kind of archive, checks the file is of that
# kind, lists it, unpacks it and compares every byte and link with the tree.
prove_kind() {
	archive="$proof/tree.$1"
	t bsdtar -a -cf "$archive" -C "$proof/tree" . || fail "$1: not written"
	[ "$(signature "$archive" "$2" "$3")" = "$3" ] || fail "$1: the file is not of that kind"
	[ "$(list_entries "$archive")" = "$(find "$proof/tree" | wc -l)" ] || fail "$1: the listing does not have every entry"
	rm -rf "$proof/out"
	mkdir "$proof/out"
	t bsdtar -xf "$archive" -C "$proof/out" --no-same-owner --no-same-permissions || fail "$1: not read back"
	diff -r --no-dereference "$proof/tree" "$proof/out" || fail "$1: what came out differs"
	say "$1: written, listed, read back, same bytes ($(wc -c < "$archive") bytes)"
}

prove_kinds() {
	make_tree "$proof/tree"
	kinds | while read -r ending offset bytes; do prove_kind "$ending" "$offset" "$bytes"; done
}

# prove_packers checks the single-file tools: xz and bzip2 pack and unpack, in
# xz's two formats; bsdtar writes a bare .gz; bsdcat unpacks all four; and xz
# and bzip2 read what bsdtar wrote.
prove_packers() {
	numbers="$proof/tree/sub dir/deep/numbers.txt"
	t xz -c "$numbers" > "$proof/p.xz" || fail "xz"
	t xz -c --format=lzma "$numbers" > "$proof/p.lzma" || fail "xz --format=lzma"
	t bzip2 -c "$numbers" > "$proof/p.bz2" || fail "bzip2"
	t bsdtar -cf "$proof/p.gz" --format=raw --gzip -C "$proof/tree/sub dir/deep" numbers.txt || fail "bsdtar raw gzip"
	for packed in p.xz p.lzma p.bz2 p.gz; do
		t bsdcat "$proof/$packed" | cmp -s - "$numbers" || fail "bsdcat $packed"
	done
	t xz -dc "$proof/p.xz" | cmp -s - "$numbers" || fail "xz -d"
	t xz -dc "$proof/p.lzma" | cmp -s - "$numbers" || fail "xz -d of .lzma"
	t bzip2 -dc "$proof/p.bz2" | cmp -s - "$numbers" || fail "bzip2 -d"
	t xz -dc "$proof/tree.tar.xz" | cmp -s - "$proof/tree.tar" || fail "xz does not read bsdtar's .tar.xz"
	t bzip2 -dc "$proof/tree.tar.bz2" | cmp -s - "$proof/tree.tar" || fail "bzip2 does not read bsdtar's .tar.bz2"
	say "xz, xz --format=lzma, bzip2, bsdtar --format=raw --gzip: packed; bsdcat, xz -d, bzip2 -d: same bytes back"
}

# make_hostile writes the hostile archives with bsdtar itself (-P keeps the
# names as given, -s renames an entry on its way in) and checks that each
# really holds the name it is meant to.
make_hostile() {
	h="$proof/hostile"
	mkdir -p "$h/abs-target" "$h/outside" "$h/src/through"
	printf 'payload\n' | tee "$h/victim" "$h/abs-target/file" > "$h/src/through/pwned"
	ln -s ../outside "$h/src/link"
	(cd "$h" && t bsdtar -cPf dotdot.tar -s ',^victim$,../escape,' victim &&
		t bsdtar -cPf dotdot.zip --format=zip -s ',^victim$,../escape,' victim &&
		t bsdtar -cPf abs.tar "$h/abs-target/file" &&
		t bsdtar -cf symlink.tar -C src -s ',^through,link,' link through/pwned) || fail "the hostile archives were not written"
	rm -r "$h/abs-target"
	[ "$(t bsdtar -tf "$h/dotdot.tar")" = ../escape ] || fail "dotdot.tar does not hold ../escape"
	[ "$(t bsdtar -tf "$h/dotdot.zip")" = ../escape ] || fail "dotdot.zip does not hold ../escape"
	[ "$(t bsdtar -tf "$h/abs.tar")" = "$h/abs-target/file" ] || fail "abs.tar does not hold an absolute name"
	[ "$(t bsdtar -tf "$h/symlink.tar" | paste -sd' ')" = "link link/pwned" ] || fail "symlink.tar does not hold link and link/pwned"
}

# refused runs one extraction, in an empty folder, that must put nothing
# outside it: $1 names the case, $2 is the path that must not exist afterwards,
# the rest is the command. What the tool printed goes into the transcript word
# for word, with what the folder then holds (directories aside).
refused() {
	what=$1
	outside=$2
	shift 2
	rm -rf "$proof/hostile/out"
	mkdir "$proof/hostile/out"
	status=0
	(cd "$proof/hostile/out" && "$@") > "$proof/hostile/said" 2>&1 || status=$?
	say "hostile, $what: exit $status, printed:"
	sed 's/^/    /' "$proof/hostile/said" | tee -a "$proof/proof.log"
	[ ! -e "$outside" ] && [ ! -L "$outside" ] || fail "$what: $outside was written"
	left=$(cd "$proof/hostile/out" && find . -mindepth 1 ! -type d | sed "s|^\\.$proof|./<proof>|" | sort | paste -sd' ')
	say "    nothing outside the folder; in it: ${left:-nothing}"
}

# prove_hostile extracts each hostile archive as a program would, without -P.
prove_hostile() {
	make_hostile
	h="$proof/hostile"
	refused "a ../ name (tar)" "$h/escape" t bsdtar -xf ../dotdot.tar
	refused "a ../ name (zip, bsdtar)" "$h/escape" t bsdtar -xf ../dotdot.zip
	refused "a ../ name (zip, bsdunzip)" "$h/escape" t bsdunzip ../dotdot.zip
	refused "an absolute name" "$h/abs-target/file" t bsdtar -xf ../abs.tar
	refused "a file through a symlink that points outside" "$h/outside/pwned" t bsdtar -xf ../symlink.tar
}

# mode_as_root unpacks setuid.tar as root in a user namespace, with the given
# extra options, and prints the mode the file came out with.
mode_as_root() {
	rm -rf "$proof/root-out"
	mkdir "$proof/root-out"
	# shellcheck disable=SC2086 # empty, or the emulator's name
	unshare -r $emu "$pbin/bsdtar" -xf "$proof/setuid.tar" -C "$proof/root-out" "$@" || fail "unpacking as root"
	stat -c %a "$proof/root-out/tool"
}

# prove_root_flags shows why the document's extraction line has its two
# options: on the board everything runs as root, and root's bsdtar restores a
# setuid bit unless told not to. Tried only where a user namespace gives a root.
prove_root_flags() {
	unshare -r true 2> /dev/null || { say "setuid as root: not tried (no user namespace on this machine)"; return 0; }
	printf 'payload\n' > "$proof/tool"
	chmod 4755 "$proof/tool"
	t bsdtar -cf "$proof/setuid.tar" --uid 0 --gid 0 -C "$proof" tool || fail "setuid.tar not written"
	[ "$(mode_as_root)" = 4755 ] || fail "root's bsdtar did not restore the setuid bit: the test shows nothing"
	[ "$(mode_as_root --no-same-owner --no-same-permissions)" = 755 ] || fail "the setuid bit survived --no-same-permissions"
	say "setuid as root: restored (4755) by a bare -x; not restored (755) with --no-same-owner --no-same-permissions"
}

# prove_wrappers runs the four sh wrappers over the host build's tools (the
# machine's sh stands in for the board's).
prove_wrappers() (
	PATH="$pbin:$PATH"
	mkdir "$proof/w"
	cd "$proof/w"
	cp "$proof/tree/sub dir/deep/numbers.txt" ./-n.txt
	gzip -k -- -n.txt && gunzip -c -- -n.txt.gz | cmp -s - ./-n.txt || fail "gzip, gunzip -c"
	rm ./-n.txt && gunzip -- -n.txt.gz && cmp -s ./-n.txt "$proof/tree/sub dir/deep/numbers.txt" || fail "gunzip"
	cp -a "$proof/tree" tree
	zip -r by-zip tree && 7z t by-zip.zip > /dev/null && 7z a by-7z.7z tree || fail "zip, 7z t, 7z a"
	7z x by-7z.7z -o"un packed" && diff -r --no-dereference tree "un packed/tree" || fail "7z x"
	if zip by-zip tree 2> /dev/null; then fail "zip overwrote an archive"; fi
	say "wrappers: gzip, gunzip, zip, 7z a/t/x did their work; zip refused to change an archive"
)

# run_proof is the whole proof with whichever tools are set.
run_proof() {
	rm -rf "$proof"
	mkdir -p "$proof"
	say "$(t bsdtar --version)"
	say "$(t xz --version | paste -sd' ')"
	prove_kinds
	prove_packers
	prove_hostile
	prove_root_flags
}

[ -f "$staging/usr/lib/libz.a" ] && [ -f "$staging/usr/lib/libzstd.a" ] ||
	fail "no static zlib and zstd in $staging: run tools/toolchain/build_userland_musl.sh"
fetch_and_check
# Changed options are a new build, of both.
options_hash=$(echo "$xz_opts $la_opts" | sha256sum | cut -c1-12)
built="$xz-$bzip2-$libarchive-rio-$options_hash"
for_host
run_stages "hosttools:$built"
write_wrappers "$archive_host/bin"
check_hosttools
for_board
run_stages "board:$built"
write_wrappers "$archive_stage/usr/bin"
check_board

# The messages of the proof in English, the names in UTF-8.
LC_ALL=C.UTF-8
export LC_ALL
proof_host
run_proof
prove_wrappers
if command -v qemu-riscv64 > /dev/null; then
	proof_board
	run_proof
else
	log "qemu-riscv64 is not installed: the board's tools were not run; the proof above is the host build's"
fi
log "stage: $archive_stage"
log "transcript: $archive_host/proof/proof.log"
