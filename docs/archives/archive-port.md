# Archive tools on RIO: the port

The operator's words: *"Zip/7zip/tar/bz/gz/xz/lzma archive support"*. This document is the port's half of it:
what was built, from what, under which licences, how to build it again, what goes onto the board, and the
command lines a desktop program should use. **Nothing here was run on the board, and nothing built for RISC-V
was run at all** (there is no `qemu-riscv64` on the build machine). What was proved, was proved with a second
build of the same sources and options for the build machine; see "Verified" and "Not verified".

## What was built, and from what

| | XZ Utils | bzip2 | libarchive |
|---|---|---|---|
| Version | **5.8.5** (2026-12-03) | **1.0.8** (2019-07-13) | **3.8.12** (2026-12-22) |
| Gives | `xz` (liblzma inside) | `bzip2` (libbz2 inside) | `bsdtar`, `bsdunzip`, `bsdcat` |
| Source | `https://github.com/tukaani-project/xz/releases/download/v5.8.5/xz-5.8.5.tar.gz` | `https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz` | `https://github.com/libarchive/libarchive/releases/download/v3.8.12/libarchive-3.8.12.tar.gz` |
| sha256 | `7393bd41ebac79c9817547f27b599a55db5574978f5902453f5a9e6665fec789` | `ab5a03176ee106d3f0fa90e381da478ddae405918153cca248e682cd0c4a2269` | `6f7a14d9988277aa115ef9b6c83a4aaae8e0ff0aa5861ed1e743dbd81f4d7454` |
| Why this one | the release `https://tukaani.org/xz/` names as stable; that page links to this file | the newest release in the project's directory at sourceware.org (`bzip2-latest.tar.gz` is the same version) | the release `https://www.libarchive.org/` names as stable |

| | |
|---|---|
| Built by | `tools/toolchain/build_archive_musl.sh` (after `build_userland_musl.sh`: zlib 1.4 and zstd 1.6.0 come from its staging tree) |
| Compiler | the B1 toolchain, `.cache/toolchains/riscv64-linux-musl`, `-O2 -mcpu=sifive-u74` |
| Stage | `.cache/b5/archive-stage/` (gitignored), laid out as the board's root: `usr/bin`, `usr/share/licenses` |
| Linking | **every tool is one static file**: no `NEEDED`, no interpreter (as the desktop programs are linked) |
| Patches | none |
| Host build | `.cache/b5/archive-host/` (throwaway): the same sources and options for the build machine, used only for the proof |

**How each download was checked.**

- xz and libarchive: the sha256 of the downloaded file equals the digest GitHub publishes for that release file
  (the releases API's `digest` field).
- bzip2: the file's sha512 (`083f5e67…8a30b9f3`) equals the line for `bzip2-1.0.8.tar.gz` in
  `https://sourceware.org/pub/bzip2/sha512.sum`.
- **Not verified: the signatures.** Each release has one, and none of the three keys is on the build machine
  (fetching keys was outside what this task was allowed to reach). `gpg --verify` read them as far as this:

  | Signature | Made | By the key (as the signature names it) |
  |---|---|---|
  | `xz-5.8.5.tar.gz.sig` | 2026-12-03 | RSA `3690 C240 CE51 B467 0D30 AD1C 38EE 757D 6918 4620` |
  | `bzip2-1.0.8.tar.gz.sig` | 2019-07-13 | RSA `1276 8A96 7959 9010 7A0D 2FDF FC57 E3CC ACD9 9A78` |
  | `libarchive-3.8.12.tar.gz.asc` | 2026-12-22 | RSA `659C 84C0 E23E A1FA 97E0 B58C C040 B508 D63D 2B36` |

  To verify later: import the key (xz's is at `https://tukaani.org/misc/lasse_collin_pubkey.txt`, bzip2's at
  `https://sourceware.org/pub/bzip2/gpgkey-5C1D1AA44BE649DE760A.gpg`), then
  `gpg --verify <signature> .cache/b5/src/<file>`. So what the pins say today is: these are the files the
  projects' download pages hand out, not more.

**XZ Utils and the 2024 backdoor (CVE-2024-3094).** The backdoor was in the release tarballs of 5.6.0
(2024-02-24) and 5.6.1 (2024-03-09), put there by a co-maintainer who has been removed since; the project's
page says so in these words: *"XZ Utils 5.6.0 (2024-02-24) and 5.6.1 (2024-03-09) release tarballs contain a
backdoor"*. What is built here is **5.8.5**, the current stable release of a later series, made by the
original maintainer after the whole history had been reviewed. Looked at in the 5.8.5 tarball itself:

- the two disguised test files that carried the payload (`tests/files/bad-3-corrupt_lzma2.xz`,
  `tests/files/good-large_compressed.lzma`) are not in it;
- `m4/build-to-host.m4`, `configure` and `Makefile.in` have none of the injected lines (`gl_am_configmake`,
  `gl_[$1]_config`);
- the GNU indirect-function (IFUNC) support the backdoor hooked into is gone from the source (`NEWS`:
  *"Remove GNU indirect function (IFUNC) support"*; `configure.ac` has no `ifunc`).

Apart from that, the backdoor's build-time trigger needed an x86-64 glibc build of a *shared* liblzma inside
a Debian or RPM package build; here liblzma is a static library for riscv64 musl. 5.8.5 is also the release
to have for its own reasons: its notes open with *"IMPORTANT: This includes security fixes"* (a data
corruption bug in the LZMA2 encoder, and faults in the threaded encoder, in 5.8.4 and older).

**bzip2 1.0.8** is from 2019 and is still the project's newest release; it is the one with the fix for
CVE-2019-12900.

## Licences

RIO is MIT. All three are fetched and built; none of their code is in this repository. The stage carries
their licence texts (`usr/share/licenses/…`), because the first two below ask that a binary comes with them.

**XZ Utils** (`COPYING`): *"liblzma is under the BSD Zero Clause License (0BSD)."* and *"The command line tools
xz, xzdec, lzmadec, and lzmainfo are under 0BSD except that, on systems that don't have a usable getopt_long,
GNU getopt_long is compiled and linked in from the 'lib' directory. The getopt_long code is under GNU
LGPLv2.1+."* and *"These scripts (xzgrep, xzdiff, xzless, and xzmore) are under GNU GPLv2+."*

- musl has `getopt_long` (`config.h`: `HAVE_GETOPT_LONG 1`), and nothing in xz's `lib/` was compiled: **no
  LGPL code is in the binary**.
- The GPL scripts are **not built and not staged** (`--disable-scripts`); the script's last check fails if
  `usr/bin` of the stage holds anything but the five tools and RIO's four wrappers.

**bzip2** (`LICENSE`): a BSD-style licence of four conditions, by Julian Seward: *"Redistributions of source
code must retain the above copyright notice…"*, *"The origin of this software must not be misrepresented…"*,
*"Altered source versions must be plainly marked as such…"*, *"The name of the author may not be used to
endorse or promote products derived from this software without specific prior written permission."*

**libarchive** (`COPYING`): *"The libarchive distribution as a whole is Copyright by Tim Kientzle and is
subject to the copyright notice reproduced at the bottom of this file"*: the two-clause BSD licence, whose
second clause is *"Redistributions in binary form must reproduce the above copyright notice, this list of
conditions and the following disclaimer in the documentation and/or other materials provided with the
distribution."* The files `COPYING` lists apart, and whether each is in the tools built here:

| Files | Licence, in `COPYING`'s words | Compiled in? |
|---|---|---|
| `libarchive/archive_read_support_filter_compress.c`, `archive_write_add_filter_compress.c` | *"a 3-clause UC Regents copyright"* (BSD) | yes (the `.Z` filter) |
| `libarchive/mtree.5` | the same | no (a manual page) |
| `libarchive/archive_parse_date.c` | *"in the public domain"* | yes |
| `libarchive/archive_blake2.h`, `archive_blake2_impl.h`, `archive_blake2s_ref.c`, `archive_blake2sp_ref.c` | *"triple-licensed with the ability to choose from CC0 1.0 Universal, OpenSSL or Apache 2.0 licenses"* | **yes** (built with `--without-libb2`, so libarchive's own BLAKE2 is used: `libb2/bundled` in the version line). **These are the only compiled-in files that are not BSD, public domain or 0BSD**; CC0, a public-domain dedication, is the one to choose, and it asks for nothing |
| *"The build files---including Makefiles, configure scripts, and auxiliary scripts"* | *"widely varying licensing terms"* | no: they run at build time and are not in the binaries |

The file headers were read as well (all `.c`/`.h` of `libarchive/`, `tar/`, `cat/`, `unzip/`,
`libarchive_fe/`): beyond `COPYING`'s list there are public-domain PPMd files (`archive_ppmd7.c`,
`archive_ppmd8.c` and their headers: *"Igor Pavlov : Public domain"*; compiled in) and more three-clause BSD
ones of the Regents (`archive_umask.c`, `libarchive_fe/lafe_fnmatch.c`, `lafe_setmode.c`,
`unzip/la_queue.h`; compiled in). No file is GPL or LGPL.

**Linked in, being static:** musl (MIT), zlib 1.4 (the zlib licence), zstd 1.6.0 (BSD three-clause or GPLv2,
at the user's choice: BSD is the choice), and the compiler's runtime (GCC's runtime library exception). All
of these are on the board already in other programs.

## The configure options, and why each

Both builds (board and host) get the same options; only the compiler lines differ.

**xz**

| Option | Why |
|---|---|
| `--disable-shared --enable-static` | liblzma is only linked into the tools |
| `--disable-scripts` | no `xzgrep`, `xzdiff`, `xzless`, `xzmore`: GPL, and they need grep, diff and a pager |
| `--disable-xzdec --disable-lzmadec --disable-lzmainfo` | `xz` does all of it |
| `--disable-lzma-links` | the names are links made on the board (below), not part of the build |
| `--disable-nls --disable-doc` | no message catalogues, no manual |
| `--enable-sandbox=no` | xz would shut itself in with Linux's Landlock. minikern has none; xz copes with a kernel that says so, but how minikern answers those calls is one unknown more, and it buys nothing there |
| `CC="riscv64-linux-musl-gcc --sysroot=<staging> --static"`, `CFLAGS="-O2 -mcpu=sifive-u74"` | see "Static" below |

Threads are in (`xz -T`): musl's are part of its libc.

**bzip2** has no configure. Its `Makefile` is run for two targets only, `libbz2.a bzip2`, because its
default target *runs* the fresh `bzip2` as a test. `CFLAGS="-O2 -mcpu=sifive-u74 -Wall -Winline
-D_FILE_OFFSET_BITS=64"` (its own flags with the optimisation replaced), `CC`, `AR`, `RANLIB` the target's.

**libarchive**

| Option | Why |
|---|---|
| `--disable-shared --enable-static`, `--enable-bsdtar=static --enable-bsdcat=static --enable-bsdunzip=static` | one file per tool |
| `--disable-bsdcpio` | not asked for |
| `--with-zlib --with-bz2lib --with-lzma --with-zstd` | gzip and zip's deflate; bzip2; xz, lzma and 7z's LZMA/LZMA2; zstd. The script fails if configure did not find one of the four (`HAVE_LIBZ`, `HAVE_LIBBZ2`, `HAVE_LIBLZMA`, `HAVE_LIBZSTD` in `config.h`) |
| `--disable-acl --disable-xattr` | no POSIX ACLs, no extended attributes |
| `--without-openssl --without-nettle --without-mbedtls --without-cng` | no crypto library. **Consequence: no AES** (below) |
| `--without-libb2` | libarchive's own BLAKE2 instead |
| `--without-lz4 --without-lzo2` | not staged, not asked for |
| `--without-xml2 --without-expat --without-xmllite --without-bsdxml` | no XML reader, so no xar archives. (expat *is* in the staging tree; it was left out as told) |
| `--without-libiconv-prefix` | no libiconv. **The C library's own `iconv` is used** (`HAVE_ICONV 1`): musl's is inside libc and costs no library. It is what turns old zip names (CP437 and the like) into UTF-8. An integrator who reads "no iconv extras" more strictly adds `--without-iconv` |
| `--enable-posix-regex-lib=libc` | `bsdtar -s` uses musl's regex |
| `--disable-rpath` | nothing to find at run time |
| `CPPFLAGS=-I<dep>/include LDFLAGS=-L<dep>/lib` | liblzma and libbz2 of this build (`.cache/b5/build/archive-board/dep`), never the build machine's |
| `PKG_CONFIG=false` | nothing may be found through the build machine's pkg-config |

**Static.** `--static` is in `CC`, and it has to be spelled that way: libtool takes `-static` for itself
(meaning "prefer its own static libraries") and still links against a shared libc; the first try came out
with `interpreter /lib/ld-musl-riscv64.so.1`. `--static` passes through to gcc. The script checks the result
with `file` and `readelf`.

## What built, and what did not

Everything asked for built, unpatched; the only fault met was the `-static` one above. bzip2's build prints
three warnings (all `-Winline`, in `blocksort.c`); xz's and libarchive's none.

What this build of libarchive handles, by its manual and its `config.h`. **Tried here were only zip, 7z
(LZMA and LZMA2), tar, and the gz, bz2, xz, lzma and zst filters**; the rest of the table is libarchive's
word:

| Reads and writes | With |
|---|---|
| zip (stored, deflate; reads also bzip2, lzma, xz, zstd entries; Zip64) | `bsdtar --format=zip`, `bsdunzip` |
| 7z: writes LZMA (default), LZMA2, bzip2, deflate, zstd, PPMd, store; reads those and the BCJ filters | `bsdtar --format=7zip` |
| tar (pax, ustar, GNU, v7), cpio, ar, shar, ISO 9660, mtree | `bsdtar` |
| reads only: rar (not all of RAR5's features), cab, lha, warc | `bsdtar` |
| gz, bz2, xz, lzma, zst, compress (`.Z`), lzip (read), uuencode, base64 | as filters of any of the above, and alone through `bsdcat`, `xz`, `bzip2` |

Not in this build:

| Not there | Why |
|---|---|
| **AES**: encrypted 7z archives, WinZip-AES zip entries | no crypto library. bsdtar says *"The file content is encrypted, but currently not supported"* (7z) or *"Decryption is unsupported due to lack of crypto library"* (zip). The old "ZipCrypto" password scheme *is* read (`--passphrase`), having its own code. Tried on the host build against archives made by the machine's `7z` and `zip` |
| xar | no XML reader |
| lz4, lzo filters | libraries not staged |
| a `gzip` that packs standard input or writes to standard output | nothing here does it cleanly: see the wrappers |

## The stage

`.cache/b5/archive-stage/`, 3,113,746 bytes:

| File | Bytes | What |
|---|---|---|
| `usr/bin/bsdtar` | 1,824,064 | static, stripped, RISC-V |
| `usr/bin/bsdunzip` | 582,856 | the same |
| `usr/bin/bsdcat` | 328,808 | the same |
| `usr/bin/xz` | 252,560 | the same |
| `usr/bin/bzip2` | 111,712 | the same |
| `usr/bin/gzip`, `gunzip`, `zip`, `7z` | 2,007 + 95 + 1,138 + 1,747 | POSIX sh wrappers of RIO's (written by the script; below) |
| `usr/share/licenses/xz/COPYING`, `COPYING.0BSD`; `bzip2/LICENSE`; `libarchive/COPYING` | 8,711 together | the licence texts |

The five tools are 3,100,000 bytes together. **All five are fully static**: `file` says *"ELF 64-bit LSB
executable, UCB RISC-V, RVC, double-float ABI, version 1 (SYSV), statically linked, stripped"* for each, and
`readelf -dl` shows no `NEEDED` and no `INTERP`. No libraries, headers or manuals are staged (a program that
wants to link libarchive or liblzma finds them, after a build, in `.cache/b5/build/archive-board/dep`, which
is a build directory and not a promise).

## On the board: the integrator's steps

The board has no `tar` and no `scp`: a file goes down an ssh pipe. From the repository's root on the
workstation, with `board` the board's ssh name:

```sh
S=.cache/b5/archive-stage
put() { ssh -o BatchMode=yes "$board" "cat > $2.new && chmod $3 $2.new && mv $2.new $2" < "$S/$1"; }
```

**The smallest set that gives everything asked for: five files, 3,100,000 bytes.**

```sh
put usr/bin/bsdtar   /usr/bin/bsdtar   755
put usr/bin/bsdunzip /usr/bin/bsdunzip 755
put usr/bin/bsdcat   /usr/bin/bsdcat   755
put usr/bin/xz       /usr/bin/xz       755
put usr/bin/bzip2    /usr/bin/bzip2    755
```

`bsdtar` alone (1.8 MB) already reads and writes every kind; a desktop program needs only it and, for a
single packed file, `bsdcat`. `xz`, `bzip2` and `bsdunzip` are there for people at a shell.

Then, if wanted, the wrappers and the licence texts:

```sh
for w in gzip gunzip zip 7z; do put usr/bin/$w /usr/bin/$w 755; done
ssh "$board" 'mkdir -p /usr/share/licenses/xz /usr/share/licenses/bzip2 /usr/share/licenses/libarchive'
for t in xz/COPYING xz/COPYING.0BSD bzip2/LICENSE libarchive/COPYING; do
    put usr/share/licenses/$t /usr/share/licenses/$t 644
done
```

**The names people type** (links to make on the board; nothing of this is in the stage):

```sh
ssh "$board" 'cd /usr/bin &&
    ln -s bsdtar tar && ln -s bsdunzip unzip && ln -s bsdcat zcat &&
    ln -s xz unxz && ln -s xz xzcat && ln -s xz lzma && ln -s xz unlzma && ln -s xz lzcat &&
    ln -s bzip2 bunzip2 && ln -s bzip2 bzcat'
```

| Name | Is | Checked on the host build |
|---|---|---|
| `tar` | `bsdtar` | `tar -tf` listed a `.tar.gz` |
| `unzip` | `bsdunzip` (its usage line: `unzip [-aCcfjLlnopqtuvy] [{-O\|-I} encoding] [-d dir] [-x pattern] [-P password] zipfile [member ...]`) | unpacked `tree.zip`, same bytes; `-l` lists |
| `zcat` | `bsdcat` | same bytes from a `.gz` |
| `unxz`, `xzcat`, `lzma`, `unlzma`, `lzcat` | `xz`, which looks at the name it was called by | each: packed or unpacked, same bytes |
| `bunzip2`, `bzcat` | `bzip2`, the same way | each: same bytes |

`unzip` printed one line worth knowing, for a symbolic link in a zip: *"unzip: Cannot set mode for
'u/./link': Operation not supported"*. The link is made; the line is noise.

**`gzip`, `gunzip`, `zip`, `7z`: what the stage offers.** No program built here answers to these names, and
the tools do the work under other spellings:

| Wanted | With the tools alone |
|---|---|
| `gunzip -c f.gz`, `zcat f.gz` | `bsdcat f.gz` |
| `gzip f` (a bare `f.gz`, not a tar) | `bsdtar -cf f.gz --format=raw --gzip f` |
| `zip -r x.zip paths` | `bsdtar -a -cf x.zip paths` |
| `unzip x.zip` | `bsdunzip x.zip`, or `bsdtar -xf x.zip` |
| `7z a x.7z paths`, `7z l`, `7z x` | `bsdtar -a -cf x.7z paths`, `bsdtar -tvf x.7z`, `bsdtar -xf x.7z` |

For the names themselves a small wrapper each is needed, and the script writes them into the stage: POSIX sh
(the board's `/bin/sh` is one: `userland/quokkaos/docs/shell.md`), every expansion quoted, no `eval`, a name
beginning with `-` or `@` never handed to bsdtar bare, an existing file never overwritten. They are thin on
purpose, and each says in its first lines what it does not offer:

| Wrapper | Does | Does not |
|---|---|---|
| `gzip [-k] [-1..-9] FILE…` | `FILE` → `FILE.gz`, original removed unless `-k`; `-d` as gunzip | pack standard input, pack to standard output (`-c`), `-r`, `-l`, `-t`, `-f`. bsdtar cannot take the data from a pipe for this, and pads what it writes to one (below) |
| `gunzip [-k] [-c] FILE.gz…`, or no file: standard input to output | through `bsdcat` | tell a `.gz` from another packing: bsdcat unpacks whatever it is, and passes through what is not packed |
| `zip [-r] [-q] ARCHIVE PATH…` | a new zip | change or add to an existing archive (it refuses), passwords, other options |
| `7z a\|l\|t\|x ARCHIVE …`, `x` with `-oDIR` | new archive (kind from the ending), list, test, unpack without owners and setuid bits | change an archive, passwords, 7-Zip's switches |

They were run on the host build with the machine's `sh` (bash) standing in for the board's; **the board's
shell has not run them**. Whether to install them at all is the integrator's call: a script that expects
GNU gzip's `-c` gets an error from this one (exit 2, a message), not a wrong file.

## Verified, on the build machine

`build_archive_musl.sh` ends with these checks and exits non-zero if any fails. The transcript of the proof
is `.cache/b5/archive-host/proof/proof.log`.

**The stage.** Each of the five tools exists, is a RISC-V ELF, statically linked, stripped, with no `NEEDED`
and no `INTERP`; the four wrappers start with `#!/bin/sh`; `usr/bin` holds those nine names and nothing
else; the four licence texts are there.

**The host build is this build.** Its `bsdtar --version` must name these versions, and `ldd` must show no
liblzma, libbz2, libarchive, libcrypto, libxml2 or libacl taken from the machine:

```
bsdtar 3.8.12 - libarchive 3.8.12 zlib/1.3.1.zlib-ng liblzma/5.8.5 bz2lib/1.0.8 libzstd/1.6.0 libb2/bundled
```

**Every kind, written and read back.** From a generated tree of eleven entries (names with a space and with
Polish letters, an empty file, an empty directory, a symbolic link, 228,894 bytes of text, 70,000 bytes that
do not pack), for each kind: `bsdtar -a -cf tree.<kind> -C tree .`; the file's first bytes are that kind's
signature; the listing of "a" below has all eleven entries; unpacked with the line of "b" below; and
`diff -r --no-dereference` finds no difference.

```
zip: written, listed, read back, same bytes (158229 bytes)
7z: written, listed, read back, same bytes (79083 bytes)
tar: written, listed, read back, same bytes (308736 bytes)
tar.gz: written, listed, read back, same bytes (157912 bytes)
tar.bz2: written, listed, read back, same bytes (128836 bytes)
tar.xz: written, listed, read back, same bytes (79880 bytes)
tar.lzma: written, listed, read back, same bytes (79824 bytes)
tar.zst: written, listed, read back, same bytes (116831 bytes)
xz, xz --format=lzma, bzip2, bsdtar --format=raw --gzip: packed; bsdcat, xz -d, bzip2 -d: same bytes back
```

(The byte counts move by a few tens of bytes from run to run: the tree is generated anew and its times are
packed with it.) The last line also covers `xz -dc` and `bzip2 -dc` reading the `.tar.xz` and `.tar.bz2` that bsdtar wrote.
By hand, once, against the machine's own tools: its `7z` (7-Zip) read bsdtar's 7z archives (`Method =
LZMA:23`, and `LZMA2:23` with `--options 7zip:compression=lzma2`), and bsdtar read a 7-Zip-made LZMA2
archive and an Info-ZIP-made zip.

**The three hostile archives** (and the first of them as a zip, for both zip readers), each unpacked in an
empty folder with no `-P`. The script fails if the outside path exists afterwards. Word for word:

```
hostile, a ../ name (tar): exit 1, printed:
    ../escape: Path contains '..': Unknown error -1
    bsdtar: Error exit delayed from previous errors
    nothing outside the folder; in it: nothing
hostile, a ../ name (zip, bsdtar): exit 1, printed:
    ../escape: Path contains '..': Unknown error -1
    bsdtar: Error exit delayed from previous errors
    nothing outside the folder; in it: nothing
hostile, a ../ name (zip, bsdunzip): exit 0, printed:
    Archive:  ../dotdot.zip
    unzip: skipping insecure entry '../escape'
    nothing outside the folder; in it: nothing
hostile, an absolute name: exit 0, printed:
    bsdtar: Removing leading '/' from member names
    nothing outside the folder; in it: ./<proof>/hostile/abs-target/file
hostile, a file through a symlink that points outside: exit 1, printed:
    link/pwned: Cannot extract through symlink link/pwned: Too many levels of symbolic links
    bsdtar: Error exit delayed from previous errors
    nothing outside the folder; in it: ./link
```

Read: the `../` entry is **refused** (bsdtar: exit 1; bsdunzip: skipped, **exit 0**, so its exit status does
not tell); the absolute name is **made harmless** (the leading `/` is dropped and the file lands under the
folder, exit 0; `<proof>` stands for the proof directory's own long path); the file through the link is
**refused**, and the link itself stays in the folder, pointing outside (`link -> ../outside`): a program that
later walks the unpacked folder must not follow links out of it. "Unknown error -1" is libarchive's own code
printed through `strerror`; it is part of the message, not a fault of the run.

**Why the extraction line has its two options.** On the board everything runs as root, and root's bsdtar
restores owners and modes by itself. Tried as root in a user namespace (`unshare -r`):

```
setuid as root: restored (4755) by a bare -x; not restored (755) with --no-same-owner --no-same-permissions
```

**The wrappers**, over the host build's tools: `gzip -k`, `gunzip -c`, `gunzip` on a file named `-n.txt`;
`zip -r`; `7z t`, `7z a`, `7z x -o"un packed"` with a byte comparison; and `zip` refusing an existing archive.

A second run says "already built" for both builds and only checks (about a second); deleting either
directory makes the next run build it again.

## Not verified, and not known until it runs

- **No RISC-V tool was run.** `qemu-riscv64` is not on the build machine. If it is installed later, the
  script runs the same proof with the board's tools under it (that branch of the script has therefore never
  run). The first thing to do on the board: `bsdtar --version`, `xz --version`, `bzip2 --help`, then one
  round trip.
- **The host build is not the board's build** in two places: it links the machine's zlib (zlib-ng 1.3.1) and
  zstd shared, where the board's has zlib 1.4 and zstd 1.6.0 static; and its libc is glibc. liblzma, libbz2
  and libarchive are the same sources with the same options.
- **Names and the locale.** bsdtar turns names into the locale's character set, and 7z stores them in
  UTF-16. Under `LC_ALL=C` on glibc, listing a 7z with a Polish name failed (*"Pathname cannot be converted
  from UTF-16LE to current locale"*, exit 1, and the entries after it missing). musl's default locale, with
  no variable set, is `C.UTF-8`, so this should not happen on the board, **but that is read from musl's
  source (`third_party/c/musl/src/locale/locale_map.c`: with `LC_ALL`, the category's variable and `LANG`
  all unset, the name becomes `"C.UTF-8"`), not seen**. A desktop program should not depend on it: start bsdtar with `LC_ALL=C.UTF-8` in its
  environment.
- **minikern.** The tools use plain files, `mmap`, threads (xz, zstd and the LZMA encoder), `utimensat`,
  `fchmod`/`fchown`, `symlink`, `link`, `chdir`/`fchdir`, `umask`. None was tried with these programs.
  `/volumes` file systems that have no links or owners (FAT) will make bsdtar print warnings for entries
  that need them.
- **The wrappers on the board's own shell**, as said.
- **The signatures**, as said.
- Not tried at all: archives larger than a few hundred kilobytes, zip64, multi-volume archives, rar, the
  `.Z` filter, `bsdtar -r`/`-u` (append: tar only, by design).

## For the next person: the command lines a desktop program should use

All verified on the host build; the outputs shown are from it. Start every one with `LC_ALL=C.UTF-8` in the
environment (names in UTF-8, messages in English), give paths as separate arguments (no shell), and treat a
non-zero exit as "incomplete": bsdtar goes on after a bad entry and reports at the end (*"Error exit delayed
from previous errors"*, exit 1).

Two things about bsdtar's arguments first:

- **An argument that begins with `@` is an archive to read**, even after `--`; one that begins with `-` is an
  option. Never pass a user's path bare: write `./name`, or use `--null -T` (in "c").
- **Write archives to a file (`-f path`), not to standard output.** To a pipe bsdtar pads its output with
  zero bytes to a multiple of 10,240: `--format=zip` to `-f x.zip` gave 107,540 bytes, to `-f -` 112,640.

### a. List any archive, with sizes

```sh
bsdtar -cf - --format=mtree --options='!all,type,size,time,link' "@$ARCHIVE"
```

It "converts" the archive into an mtree description on standard output: one line per entry, the same for
every kind (for the proof's tree, name, type, size and link were identical across all eight kinds). The
mtree writer does not pad. From `tree.zip`:

```
#mtree
. time=1798642926.0 type=dir
./empty time=1798642926.0 type=file size=0
./link time=1798642926.0 type=link link=plain.txt
./plain.txt time=1798642926.0 type=file size=6
./empty\040dir time=1798642926.0 type=dir
./sub\040dir time=1798642926.0 type=dir
./sub\040dir/a\040file.txt time=1798642926.0 type=file size=19
./sub\040dir/packed.bin time=1798642926.0 type=file size=70000
./sub\040dir/za\305\274\303\263\305\202\304\207\040g\304\231\305\233l\304\205\040ja\305\272\305\204.txt time=1798642926.0 type=file size=10
./sub\040dir/deep time=1798642926.0 type=dir
./sub\040dir/deep/numbers.txt time=1798642926.0 type=file size=228894
```

How to read it:

- A line beginning with `#` is a comment. Every other line is a name, then `key=value` words, separated by
  single spaces. Every name begins with `./` (or is `.`), whatever the archive had.
- **In a name and in a `link=` value, every byte that could confuse is written as a backslash and three
  octal digits**: space `\040`, newline `\012`, tab `\011`, backslash `\134`, `#` `\043`, `=` `\075`, and
  each byte of a non-ASCII letter (`ż` is `\305\274`). Tried with a file of each such name: all came out
  this way, in zip, 7z and tar.xz. To decode: replace each `\ooo` by its byte; the result is UTF-8. A name
  therefore never holds a real space or newline, so splitting lines at spaces is safe.
- `type=` is `file`, `dir`, `link` (symbolic; its target in `link=`), and for other things `char`, `block`,
  `fifo`, `socket`. `size=` is there for files only. `time=` is seconds, a dot, and **nanoseconds as a whole
  number** (`.0`, or nine digits as in `1798642926.782759900` from a 7z): not a decimal fraction to parse as
  a float.
- The order is the mtree writer's (within a directory, files before sub-directories), not the archive's.
- **Names are cleaned**: the hostile `../escape` is listed as `./escape`, the absolute name as
  `./tmp/…/file`. The listing says what the archive holds, not where an unsafe unpacking would have put it.
- The whole archive is read to list it (a `.tar.xz` is unpacked in memory, piece by piece, to find its
  entries); zip and 7z have a directory and are quick.
- On something that is no archive, or a cut-off one, the exit is 1 and the listing is short or empty:
  *"bsdtar: Error reading archive junk.bin: Missing type keyword in mtree specification"* (a text file),
  *"bsdtar: Lzma library error: No progress is possible"* (a cut `.tar.xz`), *"Error reading archive cut.7z:
  Seek error"* (a cut 7z). A single packed file (`notes.txt.xz`) is no archive either, and gets the first
  of these: it is for "d".

One thing to know about the `@ARCHIVE` form: a text file that is itself an mtree description counts as an
archive, and **in this form bsdtar reads the local files such a description points at** (`contents=/some/
path`). Tried: `bsdtar -cf out.tar @evil.mtree` put a local file's bytes into `out.tar`. For the listing
above that is harmless (no contents are written, only that file's size and time would show). But **never use
`@ARCHIVE` to turn an untrusted archive into another archive** without having checked what it is. Plain
`-x` and `-t` do not do this (tried: the entry came out empty).

### b. Extract safely into a chosen folder

```sh
bsdtar -xf "$ARCHIVE" -C "$FOLDER" --no-same-owner --no-same-permissions
```

Never `-P`. The folder must exist (*"bsdtar: could not chdir to 'missing'"*, exit 1, otherwise). Without
`-P`, bsdtar refuses `..` in names, drops a leading `/`, and will not write through a symbolic link (the
hostile archives above). The two options stop root's bsdtar from giving files the archive's owners and its
setuid, setgid and sticky bits (above: `4755` becomes `755`); modes otherwise follow the archive, cut by the
umask. Output of a good run: nothing, exit 0; the proof's tree came out of each of the eight kinds this way,
byte for byte.

- Unpack into a **new, empty folder** made by the program, not into one that has things in it: by default
  bsdtar **overwrites** files of the same name (tried: a changed file was replaced). `-k` keeps existing
  files instead (tried: kept, exit 0, silently).
- One entry only: add its name as the archive has it, as a further argument (tried:
  `… './sub dir/a file.txt'`). The name is a pattern for bsdtar (`*`, `?`, `[`), and the listing's cleaned
  name is not always the archive's own spelling (`./x` against `x`): to be sure, unpack everything and take
  what is wanted.
- What remains the program's to guard: **size**. Nothing here limits how much an archive unpacks to (a few
  kilobytes of xz can be gigabytes). The listing gives the sizes beforehand for zip and 7z cheaply; add them
  up and compare with the free space before unpacking. And **links**: unpacked symbolic links may point
  anywhere (the `link -> ../outside` above); do not follow them out of the folder.
- An encrypted entry fails with the messages quoted earlier; there is no AES in this build.

### c. Create each kind from a list of paths

```sh
bsdtar -a -cf "$NEW_ARCHIVE" -C "$BASE" --null -T "$LIST"
```

`-a` takes the kind from the ending: `.zip`, `.7z`, `.tar`, `.tar.gz`/`.tgz`, `.tar.bz2`/`.tbz2`,
`.tar.xz`/`.txz`, `.tar.lzma`, `.tar.zst`. `$LIST` is a file of names, each ended by a NUL byte, relative
to `$BASE`; read this way, names are taken literally (tried with `-dash`, `@at` and `sp ace`: all three
stored under exactly those names), which is why this form and not names as arguments. Directories are taken
with what is in them. Tried from a list of `plain.txt`, `sub dir`, `link`:

```
zip: exit 0 8 entries, 157741 bytes
7z: exit 0 8 entries, 79057 bytes
tar: exit 0 8 entries, 307200 bytes
tar.gz: exit 0 8 entries, 157943 bytes
tar.bz2: exit 0 8 entries, 128685 bytes
tar.xz: exit 0 8 entries, 79804 bytes
tar.lzma: exit 0 8 entries, 79749 bytes
```

- A path that does not exist: *"bsdtar: nope: Cannot stat: No such file or directory"*, exit 1, **and the
  archive is still written with the rest**. Delete it on a non-zero exit.
- bsdtar overwrites `$NEW_ARCHIVE` without asking: check first. Write to a temporary name in the same
  folder and rename when the exit is 0.
- Symbolic links are stored as links. `-L` stores what they point at instead.
- 7z is written with LZMA by default, which every 7-Zip reads. LZMA2:
  `--format=7zip --options=7zip:compression=lzma2` in place of `-a` (tried; 7-Zip reads it).
- The archive records the files' owners (root's, on the board) and modes. For an archive to hand to
  others, `--uid 0 --gid 0` or `--numeric-owner` say it plainly.
- A bare `.gz` of one file (not a tar): `bsdtar -cf "$FILE.gz" --format=raw --gzip "./$FILE"`; likewise
  `--bzip2`, `--xz`, `--lzma`, `--zstd`. Or `xz -k "$FILE"`, `bzip2 -k "$FILE"`.

### d. Unpack a single packed file

```sh
bsdcat "./$PACKED" > "$TARGET"
```

One command for `.gz`, `.bz2`, `.xz`, `.lzma`, `.zst` (and `.Z`): it looks at the bytes, not the name.
Tried:

```
p.gz: exit 0 228894 bytes same
p.bz2: exit 0 228894 bytes same
p.xz: exit 0 228894 bytes same
p.lzma: exit 0 228894 bytes same
```

- A cut-off file: *"bsdcat: …/cut.xz: Lzma library error: No progress is possible"*, exit 1, **with the
  part before the cut already written**: write to a temporary name and delete it on a non-zero exit.
- A file that is not packed at all is copied through unchanged, exit 0 (tried). To know whether a file *is*
  packed, look at its first bytes (gz `1f 8b`, bz2 `42 5a 68`, xz `fd 37 7a 58 5a 00`, zst `28 b5 2f fd`;
  `.lzma` has no signature) before calling it.
- A `.tar.gz` given to bsdcat comes out as the tar. To choose between "b" and "d" for a file: try the listing
  of "a"; if it fails and the first bytes are a packer's, it is a single packed file.
- The size is not known beforehand, and is not limited: the same care as in "b".

## For the integrator to decide

1. **What goes on the board.** `bsdtar` and `bsdcat` are enough for a desktop program (2.15 MB); the other
   three tools and the links are for people at a shell (3.1 MB in all).
2. **The wrappers** (`gzip`, `gunzip`, `zip`, `7z`): install them, knowing what they do not do, or leave the
   names absent. A real gzip (GNU's is GPL: fetched and built, never copied; or a small one of RIO's own over
   zlib) is the other way to have `gzip -c`.
3. **Encrypted archives.** None can be opened that use AES (most password-protected 7z and modern zip).
   Having it means a crypto library in the staging tree first (the same question as CUPS's TLS:
   `docs/printing/cups-port.md`), then `--with-openssl` or `--with-mbedtls` here.
4. **iconv.** musl's own is linked in, for old zip names. `--without-iconv` if "no iconv" was meant
   strictly; then names that are neither UTF-8 nor ASCII come out as bsdtar's best guess.
5. **zstd** linked cleanly and is in (`.tar.zst`, zstd in zip and 7z). It adds to bsdtar's size; without it
   (`--without-zstd`) nothing asked for is lost.
6. **The signatures** of the three tarballs are unchecked; the sha256 pins rest on the projects' download
   pages alone.
7. **xz's sandbox** is off (`--enable-sandbox=no`), for minikern's sake. If minikern ever has Landlock, or
   answers its calls with "no such call", it can be on again.
8. **A plan row.** This work has no card in `docs/plan/devplan.csv`; nothing was changed there.
