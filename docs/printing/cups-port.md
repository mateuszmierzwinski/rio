# CUPS on RIO: the port (plan E5.7)

The card: *"Printing: a port of CUPS. Done when: a document is printed on a network printer from a program on
the board."* This document is the port's half of it: what was built, from what, how to build it again, and what
the integrator does on the board. **Nothing here was run on the board, and no printer was contacted.** What was
checked on the build machine is under "Verified"; what could not be is under "Not known until it runs".

## What was built, and from what

| | |
|---|---|
| Program | OpenPrinting CUPS **2.4.21** (released 2026-12-08), the current release of the stable 2.4 series |
| Source | `https://github.com/OpenPrinting/cups/releases/download/v2.4.21/cups-2.4.21-source.tar.gz` |
| sha256 | `7ec48cf2a818266a31f8c38cb4c986c689f7776605de83b352a55e7281bea70f` |
| Built by | `tools/toolchain/build_cups_musl.sh` (after `build_userland_musl.sh`: zlib comes from there) |
| Compiler | the B1 toolchain, `.cache/toolchains/riscv64-linux-musl` (gcc 15.1.0, musl 1.2.6), `-O2 -mcpu=sifive-u74` |
| Stage | `.cache/b5/cups-stage/`, laid out as the board's root; 7.1 MB, of which 4.4 MB are ipptool's sample documents |
| Linking | dynamic, against musl; libraries in `/usr/lib` (musl's own search path, so no rpath: as VLC and FFmpeg) |
| Patches | none: 2.4.21 builds against musl 1.2.6 as it is |

**Why 2.4 and not 2.5 or libcups 3.** 2.4 is the series OpenPrinting maintains as stable; it still has the
scheduler, the `lp` family and `lpadmin -m everywhere` in one source, and it can still be built without a TLS
library, which the staging tree does not have.

**How the download was checked.** The sha256 of the downloaded file equals the digest GitHub publishes for that
release file (the releases API's `digest` field for `cups-2.4.21-source.tar.gz`). The release also carries a
detached signature (`cups-2.4.21-source.tar.gz.sig`: EdDSA, made 2026-12-08, issuer fingerprint
`7082 A0A5 0A2E 9264 0F38 80E0 E452 2DCC 9B24 6FF7`). **The signature was not verified**: that public key is not
on the build machine, and fetching a key was outside what this task was allowed to reach. To verify it later:
import the key, then `gpg --verify cups-2.4.21-source.tar.gz.sig .cache/b5/src/cups-2.4.21-source.tar.gz`, and
add the fingerprint's owner to the script's header as the other scripts do.

**Licence.** Apache-2.0 with CUPS's exceptions. From the tarball's `LICENSE`: *"Apache License, Version 2.0,
January 2004"*. From its `NOTICE`:

> Copyright © 2020-2025 by OpenPrinting
> Copyright © 2007-2019 by Apple Inc.
> Copyright © 1997-2007 by Easy Software Products.
>
> -- CUPS Exceptions to the Apache 2.0 License --
>
> As an exception, if, as a result of your compiling your source code, portions of this Software are embedded
> into an Object form of such source code, you may redistribute such embedded portions in such Object form
> without complying with the conditions of Sections 4(a), 4(b) and 4(d) of the License.
>
> In addition, if you combine or link compiled forms of this Software with software that is licensed under the
> GPLv2 ("Combined Software") and if a court of competent jurisdiction determines that the patent provision
> (Section 3), the indemnity provision (Section 9) or other Section of the License conflicts with the conditions
> of the GPLv2, you may retroactively and prospectively choose to deem waived or otherwise exclude such
> Section(s) of the License, but only in their entirety and only with respect to the Combined Software.

`NOTICE` also names the MD5 code (Aladdin Enterprises, a zlib-style permission) and the Kerberos support code
(not compiled here). CUPS is fetched and built; none of it is in this repository. A program of RIO's (MIT) may
link libcups. Whoever ships the binaries ships `LICENSE` and `NOTICE` with them (Apache-2.0, section 4).

## The configure options, and why each

Where things are on the board:

| Option | Why |
|---|---|
| `--host=riscv64-linux-musl --build=<this machine>` | a cross build: configure runs nothing it compiles |
| `--prefix=/usr --exec-prefix=/usr --libdir=/usr/lib` | programs in `/usr/bin` and `/usr/sbin`, libcups where musl looks, helpers in `/usr/lib/cups` |
| `--sysconfdir=/etc --localstatedir=/var` | `/etc/cups`, `/var/spool/cups` |
| `--with-cachedir=/var/cache/cups --with-logdir=/var/log/cups` | named, not left to a guess |
| `--with-rundir=/run/cups --with-domainsocket=/run/cups/cups.sock` | the board's `/run`; configure's default would be `/var/run` |
| `--with-pkgconfpath=/usr/lib/pkgconfig --with-docdir=/usr/share/cups/doc` | as the other staged libraries; the doc root is compiled in but nothing is installed there |
| `--with-cups-user=lp --with-cups-group=lp --with-system-groups=root` | configure would otherwise read the *build machine's* `/etc/passwd`. Filters and backends run as `lp`; members of `root` administer |
| `--with-languages=none` | no message catalogues: English is compiled in |
| `--with-components=all` | the scheduler and the commands, not only the library (which directories are then built is below) |
| `--with-optim="-O2 -mcpu=sifive-u74"` | RIO has one target, the JH7110. CUPS adds `-fPIC -fstack-protector-strong -D_GNU_SOURCE` itself |
| `CC="riscv64-linux-musl-gcc --sysroot=<staging>"` (and `CXX`) | zlib's header and library come from the staging tree, nothing from the build machine (as VLC's build) |

What is switched off, each by name:

| Option | What it removes |
|---|---|
| `--disable-dbus` | D-Bus (the dbus notifier, colord) |
| `--disable-pam` | PAM: no password logins to cupsd. Local administration still works: over the domain socket, by peer credentials or cupsd's local certificate |
| `--disable-gssapi` | Kerberos |
| `--disable-libusb` | libusb. The `usb` backend that is built is the plain `/dev/usb/lp*` one; RIO has no such devices and it is not needed |
| `--disable-acl` | POSIX ACLs |
| `--disable-tcp-wrappers`, `--disable-libpaper` | libwrap, libpaper |
| `--with-dnssd=no` | Avahi and mDNSResponder. No printer is found by name, none is announced; **no `ippfind` and no `dnssd` backend are built** |
| `--with-tls=no` | TLS (below) |
| `--with-ondemand=no --with-systemd=no --with-rcdir=no --with-container=none` | systemd, launchd, upstart, CUPS's own rc script, snap. RIO's service is an OpenRC script (below) |
| `--disable-webif --disable-browsing` | the web interface and browsing are off in the default `cupsd.conf` |
| `--disable-unit-tests --disable-debug --disable-static` | the tests would be run by the build; no static libcups is installed |

**Directories of CUPS that are built** (`make BUILDDIRS=…`, in CUPS's own order): `cups` (the library), `tools`,
`filter`, `backend`, `berkeley`, `monitor`, `notifier`, `ppdc`, `scheduler`, `systemv`, `conf`, `data`,
`examples`. **Left out**: `cgi-bin`, `templates`, `doc` (the web interface and its help), `desktop` (a menu
entry), `locale` (catalogues), `man` (the manual, and `mantohtml`, a program the build compiles and then runs).

**The cross-build's traps.** CUPS's build runs programs it has just compiled in four places: `man`
(`mantohtml`), `locale` (`po2strings`, `checkpo`), `ppdc`'s `genstrings`, and the unit tests. The first two
directories are not built; `ppdc`'s `all` target only compiles and links (its `genstrings` rule is not part of
it, and configure leaves the "local" targets empty when cross-compiling); the tests are off. So nothing built
for RISC-V is run on the build machine, and no host-side helper was needed. `make` runs without `-k`; the
script stops at the first failure, and afterwards checks each file it promises (below). CUPS's `install` strips
with the build machine's `strip` (`install -s`); the script installs unstripped (`INSTALL_BIN`, `INSTALL_LIB`
overridden) and strips with the target's.

**musl.** No patch and no workaround was needed. configure found `getgrouplist`, `res_init`, `getifaddrs`,
`iconv`, `strlcpy`, `statvfs`, `tm_gmtoff` and `epoll`; it found no `arc4random` (CUPS falls back to `random`)
and no `rresvport_af` (only the `lpd` backend's reserved-port option uses it). The build log has one warning
(a `-Wformat-overflow` note). If a later version needs a patch, it goes to `patches/cups/<version>/NNNN-*.patch`
with a header saying what and why, under CUPS's licence, applied by the script as Mesa's are.

## TLS: not in

The staging tree (`.cache/b5/staging`) has no TLS library, so CUPS is built with `--with-tls=no`. Consequences:

- **`ipps://` and `https://` do not work**: not in `ipptool`, not in the `ipp` backend, not in `lpadmin -v`.
  A printer that redirects IPP to TLS or accepts jobs only over `ipps` cannot be used. Most network printers
  still answer plain `ipp://<address>:631/ipp/print`; many can be set to require TLS, and such a setting has
  to be off.
- cupsd offers no HTTPS and makes no certificate (`/etc/cups/ssl` stays empty).
- Without a TLS library libcups hashes only MD5: SHA-2 digests (HTTP Digest with SHA-256,
  `job-password-encryption`) are refused. Nothing on the driverless path needs them.

What adding it takes: one more stage before CUPS that builds a TLS library CUPS 2.4 supports into the staging
tree (OpenSSL 3 or LibreSSL: Apache-2.0 / ISC-style, both fine beside MIT; or GnuTLS, LGPL, with nettle, gmp and
libtasn1 as three more stages), then `--with-tls=openssl` in place of `--with-tls=no`, and `libssl.so.3` and
`libcrypto.so.3` (about 5 MB) on the board, with a CA bundle only if printers' certificates are to be
checked (CUPS trusts on first use by default). The board already carries Alpine's `libssl.so.3` and
`libgnutls.so.30` in `/opt/alpine/lib` for Firefox (`docs/ui/firefox-port.md`), but `.cache/ports/alpine/root`
has no headers for either, and binding CUPS to Firefox's private libraries is a decision of its own.

## What is not built, and why

| Not built | Why |
|---|---|
| `ippfind`, the `dnssd` backend | CUPS builds them only with DNS-SD; there is no Avahi. Printers are named by address |
| TLS (`ipps`, HTTPS) | above |
| the web interface (`cgi-bin`, templates, help) | not needed to print; its help pages need a build-time helper run |
| the manual pages, message catalogues, the desktop entry | not needed on the board |
| **any filter from PDF, PostScript, text or images to raster** | CUPS does not ship one for Linux: `pdftoraster`, `texttopdf`, `imagetoraster` are *cups-filters*, another project (and `pdftops` was not asked for). See "What can be printed" |
| D-Bus, PAM, Kerberos, libusb, ACL support | switched off, above |

## What can be printed

With CUPS alone, **a document reaches the printer in the format it was handed in**, so it must be one the
printer takes. An IPP Everywhere printer takes PWG Raster (`image/pwg-raster`) and JPEG always, and PDF almost
always; AirPrint ones take URF. `get-printer-attributes` (below) lists them under `document-format-supported`.

- For a queue made with `-m everywhere`, cupsd writes a PPD that passes `application/pdf`, `image/jpeg`,
  `image/png`, `image/pwg-raster` and `image/urf` straight through, each only if the printer lists it.
- `rastertopwg` (staged) turns CUPS Raster into PWG Raster or URF: of use to a program that draws pages
  through libcups's raster interface.
- Plain text and PostScript are **not** converted to anything: `lp file.txt` is refused by cupsd
  ("Unsupported document-format") unless the printer itself lists `text/plain`.

So "a program on the board prints" means, with this port, a program that makes a PDF (cairo, staged for GTK,
has its PDF surface: `cairo-pdf.h` is in the staging tree), a JPEG or a PWG raster. GTK 3's print dialog talks to CUPS through its
own `cups` print backend, which the staged GTK was not built with (`build_gtk_musl.sh`: `-Dprint_backends=file`).

## The stage

`.cache/b5/cups-stage/` (sizes in bytes, stripped):

| Directory | Files | Bytes | What |
|---|---|---|---|
| `usr/lib` | 2 + 2 links | 564,616 | `libcups.so.2` (554,648), `libcupsimage.so.2` (9,968), `libcups.so`, `libcupsimage.so` |
| `usr/bin` | 16 | 764,188 | `lp` `lpr` `lpq` `lprm` `lpstat` `lpoptions` `cancel` `ipptool` (76,664) `ippeveprinter` `cupstestppd` `cups-config` `ppdc` `ppdhtml` `ppdi` `ppdmerge` `ppdpo` |
| `usr/sbin` | 8 + 3 links | 507,936 | `cupsd` (382,072) `lpadmin` `lpinfo` `lpc` `lpmove` `cupsctl` `cupsfilter` `cupsaccept`; `cupsenable` `cupsdisable` `cupsreject` are links to `cupsaccept` |
| `usr/lib/cups/backend` | 5 + 1 link | 205,576 | `ipp` (72,784) `lpd` `socket` `snmp` `usb`; `http` is a link to `ipp` |
| `usr/lib/cups/filter` | 7 | 133,488 | `rastertopwg` `pstops` `gziptoany` `commandtops` `rastertoepson` `rastertohp` `rastertolabel` |
| `usr/lib/cups/daemon` | 4 | 165,648 | `cups-exec` (cupsd starts every filter and backend through it) `cups-driverd` `cups-deviced` `cups-lpd` |
| `usr/lib/cups/command`, `monitor`, `notifier` | 6 | 86,272 | `ippevepcl` `ippeveps`; `bcp` `tbcp`; `mailto` `rss` |
| `etc/cups` | 6 | 20,696 | `cupsd.conf`, `cups-files.conf`, `snmp.conf`, each with a `.default` twin; empty `ppd/`, `ssl/` |
| `usr/share/cups/mime` | 2 | 7,814 | `mime.types`, `mime.convs` |
| `usr/share/cups/ipptool` | 67 | 4,430,622 | 52 `.test` files (`get-printer-attributes.test`, `print-job.test`, …) and sample documents (`onepage-a4.pdf` 22,935, `testfile.jpg`, …) |
| `usr/share/cups/drv`, `ppdc`, `examples` | 18 | 72,503 | `sample.drv` and the PPD compiler's definitions |
| `usr/include/cups`, `usr/lib/pkgconfig` | 16 | 186,078 | headers and `cups.pc`: for building against libcups, not for the board |
| `var/spool/cups/tmp`, `var/cache/cups/rss`, `var/log/cups`, `run/cups/certs` | | | empty directories |

Whole stage: 7,145,534 bytes.

### What each binary needs (`readelf -d`, NEEDED)

| Binary | NEEDED | From |
|---|---|---|
| `libcups.so.2` | `libz.so.1`, `libc.so` | zlib 1.4 from the staging tree (`/usr/lib/libz.so.1`, on the board already: FFmpeg needs it); musl |
| `libcupsimage.so.2` | `libcups.so.2`, `libc.so` | the stage; musl |
| every program, backend, filter and helper not named below | `libcups.so.2`, `libc.so` | the stage; musl |
| `cupsd`, the `usb` backend | `libz.so.1`, `libcups.so.2`, `libc.so` | as above |
| `cups-driverd`, `ppdc`, `ppdhtml`, `ppdi`, `ppdpo` | `libz.so.1`, `libcups.so.2`, `libstdc++.so.6`, `libgcc_s.so.1`, `libc.so` | the last two from the toolchain (`.cache/toolchains/riscv64-linux-musl/riscv64-linux-musl/lib`), on the board already for Mesa and VLC |
| `ppdmerge` | `libcups.so.2`, `libstdc++.so.6`, `libgcc_s.so.1`, `libc.so` | as above |

`libc.so` is musl itself: every program's interpreter is `/lib/ld-musl-riscv64.so.1`, which answers for it.
No binary has an rpath or runpath. **None of the minimal sets below needs libstdc++.**

## Verified, on the build machine

`build_cups_musl.sh` ends with `check_cups`, and exits non-zero if any of this fails:

- each of 25 named programs, backends, filters and helpers exists, is a RISC-V ELF with musl's interpreter, and
  is stripped; `libcups.so.2` and `libcupsimage.so.2` are RISC-V shared objects;
- every NEEDED library of each is in the stage, the staging tree or the toolchain's library directory;
- `cupsd.conf`, `cups-files.conf`, `mime.types`, `mime.convs`, `get-printer-attributes.test` and
  `print-job.test` are there and not empty; the four state directories exist;
- no ELF file in the stage is for another machine.

A second run says "already built" and only checks; deleting the stage makes the next run build it again (the
stage's record is `cups-stage/.stages`, inside it).

**Not run.** `qemu-riscv64` (user mode) is not installed on the build machine, so `lp --help`,
`ipptool --help` and `cupsd -t` were not run anywhere. The first thing to do on the board is exactly that
(step 3 below).

## On the board: the integrator's steps

The board has no `tar` and no `scp`: a file goes down an ssh pipe, as `userland/ui/install_board.sh` does it.
From the repository's root on the workstation, with `board` the board's ssh name:

```sh
S=.cache/b5/cups-stage
put() { ssh -o BatchMode=yes "$board" "cat > $2.new && chmod $3 $2.new && mv $2.new $2" < "$S/$1"; }
```

### A. The smallest set: ask a printer, print one page, no daemon

`ipptool` speaks IPP to the printer itself. Four files, **633,239 bytes** (656,174 with the sample page):

| File | Bytes | To | Mode |
|---|---|---|---|
| `usr/lib/libcups.so.2` | 554,648 | `/usr/lib/libcups.so.2` | 755 |
| `usr/bin/ipptool` | 76,664 | `/usr/bin/ipptool` | 755 |
| `usr/share/cups/ipptool/get-printer-attributes.test` | 1,264 | same path under `/` | 644 |
| `usr/share/cups/ipptool/print-job.test` | 663 | same path under `/` | 644 |
| `usr/share/cups/ipptool/onepage-a4.pdf` (a page to print; optional) | 22,935 | same path under `/` | 644 |

`/usr/lib/libz.so.1` must be on the board (it is if FFmpeg is; otherwise
`.cache/b5/staging/usr/lib/libz.so.1.4`, 89,896 bytes, as `/usr/lib/libz.so.1`).

```sh
ssh "$board" 'mkdir -p /usr/share/cups/ipptool'
put usr/lib/libcups.so.2 /usr/lib/libcups.so.2 755
put usr/bin/ipptool /usr/bin/ipptool 755
for f in get-printer-attributes.test print-job.test onepage-a4.pdf; do
    put usr/share/cups/ipptool/$f /usr/share/cups/ipptool/$f 644
done
```

1. **Does it run:** `ipptool --help` prints its usage.
2. **Ask the printer, printing nothing:**
   ```sh
   ipptool -tv ipp://<address>/ipp/print get-printer-attributes.test
   ```
   A bare file name is looked for in `/usr/share/cups/ipptool/`, where the stage has it. The answer ends with
   `[PASS]`; read `document-format-supported` (what the printer takes), `printer-state` and
   `printer-state-reasons` (is it ready), `ipp-versions-supported`, `uri-security-supported` (if this says only
   `tls`, the printer wants `ipps`: see TLS). `/ipp/print` is IPP Everywhere's path; older printers answer at
   `/ipp` or `/`. The port is 631.
3. **Print one page:**
   ```sh
   ipptool -tv -f /usr/share/cups/ipptool/onepage-a4.pdf ipp://<address>/ipp/print print-job.test
   ```
   ipptool names the format from the file's ending (`.pdf`, `.jpg`, `.png`, `.pwg`, `.ps`, `.txt`): the
   printer must list it. If it has no PDF, `testfile.jpg` in the same stage directory is a JPEG. `[PASS]` and
   a `job-id` mean the printer accepted the job. A US-Letter printer takes `onepage-letter.pdf`.

That alone meets the card's words if the "program on the board" may be one that runs ipptool. A queue, `lp`
and a spooler need the daemon.

### B. With the daemon: a queue, and `lp -d <queue> file`

In addition to set A, ten files, **555,380 bytes** (1,188,619 with set A, without the sample page):

| File | Bytes | To | Mode |
|---|---|---|---|
| `usr/sbin/cupsd` | 382,072 | `/usr/sbin/cupsd` | 755 |
| `usr/lib/cups/daemon/cups-exec` | 10,144 | same path under `/` | 755 |
| `usr/lib/cups/backend/ipp` | 72,784 | same path under `/` | 755 |
| `usr/sbin/lpadmin` | 26,848 | `/usr/sbin/lpadmin` | 755 |
| `usr/bin/lp` | 18,496 | `/usr/bin/lp` | 755 |
| `usr/bin/lpstat` | 27,016 | `/usr/bin/lpstat` | 755 |
| `usr/share/cups/mime/mime.types` | 6,251 | same path under `/` | 644 |
| `usr/share/cups/mime/mime.convs` | 1,563 | same path under `/` | 644 |
| `etc/cups/cups-files.conf` | 2,847 | `/etc/cups/cups-files.conf` | 640 |
| `etc/cups/cupsd.conf` (the stage's, CUPS's default) | 7,359 | `/etc/cups/cupsd.conf` | 640 |

Useful but not needed for one page: `usr/bin/cancel`, `usr/sbin/cupsaccept` (with `cupsenable`, `cupsdisable`
as links to it: a queue that stopped after an error is started again with `cupsenable <queue>`),
`usr/lib/cups/filter/rastertopwg`.

cupsd refuses a helper that is not owned by root or that group or others may write. A backend that others may
not execute (mode 700) is run as root; 755 runs it as `lp`, which is enough for a network printer.

**Directories** (cupsd sets their owners and modes itself when it starts, as root):

```sh
ssh "$board" 'mkdir -p /etc/cups/ppd /etc/cups/ssl /var/spool/cups/tmp /var/cache/cups /var/log/cups \
    /run/cups/certs /usr/lib/cups/backend /usr/lib/cups/daemon /usr/lib/cups/filter /usr/share/cups/mime'
```

`/run/cups` must exist before cupsd starts; if `/run` is emptied at boot, the service script makes it (below).

**Accounts.** musl programs read `/etc/passwd` and `/etc/group`. cupsd needs:

- a group `root` in `/etc/group` (`root:x:0:`): it is `SystemGroup`, and an unknown one is a configuration
  error that stops cupsd;
- a user `root` in `/etc/passwd`: `lpadmin` is recognised over the socket by its uid, which cupsd then looks up;
- a user and group `lp` for filters and backends (for instance `lp:x:7:7:lp:/var/spool/cups:/bin/false` and
  `lp:x:7:`). Without them cupsd falls back to uid and gid 65534.

**`/etc/cups/cupsd.conf`.** The stage's file is CUPS's default and is the one to start with. A minimal one for
a board with one user, local printing only, no network listener:

```
LogLevel warn
MaxLogSize 0
Listen /run/cups/cups.sock
Browsing No
WebInterface No
DefaultAuthType Basic

<Location />
  Order allow,deny
  Allow localhost
</Location>

<Policy default>
  JobPrivateAccess default
  JobPrivateValues default
  SubscriptionPrivateAccess default
  SubscriptionPrivateValues default
  <Limit CUPS-Add-Modify-Printer CUPS-Delete-Printer CUPS-Add-Modify-Class CUPS-Delete-Class CUPS-Set-Default CUPS-Get-Devices Pause-Printer Resume-Printer Enable-Printer Disable-Printer Hold-New-Jobs Release-Held-New-Jobs CUPS-Accept-Jobs CUPS-Reject-Jobs>
    AuthType Default
    Require user @SYSTEM
    Order deny,allow
  </Limit>
  <Limit All>
    Order deny,allow
  </Limit>
</Policy>
```

This minimal file was written from CUPS's documentation and default, and has not been read by a cupsd:
`cupsd -t` on the board is its test. `cups-files.conf` is used as staged (it names `SystemGroup root`, the
logs in `/var/log/cups`, and nothing else that is not a default).

**`/etc/cups/client.conf`** is not needed: the commands' compiled-in default is the socket
`/run/cups/cups.sock`. Only if a client must be pointed elsewhere:

```
ServerName /run/cups/cups.sock
```

**Start it, by hand first:**

```sh
cupsd -t                 # reads both files and says what is wrong; exit 0 when nothing is
cupsd -f &               # in the foreground of this shell; errors go to /var/log/cups/error_log
lpstat -r                # "scheduler is running"
```

**Add a driverless queue for an IPP Everywhere printer by its address:**

```sh
lpadmin -p office -E -v ipp://<address>/ipp/print -m everywhere
lpstat -p office -v      # the queue, idle and enabled, and its device
lpadmin -d office        # optional: make it the default, so lp needs no -d
```

cupsd asks the printer for its attributes at that moment and writes `/etc/cups/ppd/office.ppd` from them: the
printer must be on and reachable, or the command fails. `lpinfo -m` and other models are not part of the
minimal set (they need `cups-driverd`, which needs libstdc++).

If the printer cannot be asked that way, a queue without a PPD sends files untouched:
`lpadmin -p office -E -v ipp://<address>/ipp/print -m raw` (CUPS calls this deprecated; it works in 2.4).

**Print one page:**

```sh
lp -d office /usr/share/cups/ipptool/onepage-a4.pdf      # "request id is office-1 (1 file(s))"
lpstat -o                                               # still listed while it is on its way
lpstat -W completed -o                                  # listed here when the printer took it
```

When it does not arrive: `lpstat -p office` gives the reason; `/var/log/cups/error_log` gives more with
`LogLevel debug` in `cupsd.conf` (then restart cupsd). `lp -h <host>` names another *CUPS server*, not a
printer: to send to a printer with no queue, use ipptool (set A).

### A service script, as it would look

Not installed and not in `userland/rootfs`: the text for whoever adds it, in the form of
`userland/rootfs/etc/init.d/soundd`. `/etc/init.d/cupsd`:

```sh
#!/sbin/openrc-run
description="the print spooler: queues for network printers, jobs from lp and from programs (plan E5.7)"
command=/usr/sbin/cupsd
# -f: in the foreground, under the supervisor; cupsd would otherwise fork away from it.
command_args="${CUPSD_ARGS:--f}"
required_files="/etc/cups/cupsd.conf /etc/cups/cups-files.conf"
ready_file=/run/cups/cups.sock
respawn_policy=on-failure
respawn_delay=2s..30s
respawn_max=5
respawn_period=120s

# cupsd keeps its socket and its certificates in /run/cups, which a boot empties.
start_pre() {
	mkdir -p /run/cups/certs /var/spool/cups/tmp /var/cache/cups /var/log/cups
}

# A printer is on the network; nothing waits for cupsd.
depend() {
	after network
}
```

It goes in the default runlevel (a script not listed in `userland/rootfs/etc/levels` does). `ready_file`
is QuokkaOS's extension (`userland/quokkaos/docs/openrc.md`): `start` returns when the socket is there.
The default file's `IdleExitTimeout 60` does nothing here: cupsd leaves when idle only if it was started on
demand (systemd, launchd), which this build has not got.

## Not known until it runs

- **Whether cupsd starts on minikern at all.** It uses `epoll`, Unix sockets with `SO_PEERCRED`, `fork` and
  `posix_spawn`, `setgroups`/`setgid`/`setuid` in the child, `chown` and `chmod` on its directories, file locks
  and threads (the `everywhere` query runs in one). Each is a Linux call the kernel is said to have; none was
  tried with CUPS. Permission fix-ups that fail are logged and not fatal (CUPS's default `FatalErrors config`).
- If `SO_PEERCRED` is not answered, `lpadmin` as root falls back to cupsd's local certificate
  (`/run/cups/certs/0`), which needs nothing from the kernel but files.
- Name lookups: the examples use addresses. A printer named by host name needs the board's resolver.
- Whether a printer at hand takes PDF: step A.2 says.

## For the integrator to decide

1. **Daemon or not.** Set A (ipptool, 0.63 MB) prints with no service. Set B (1.19 MB) gives queues, `lp`,
   and a libcups any program can link; it needs `/etc/passwd`, `/etc/group` and a service.
2. **TLS.** Not in. If the printer at hand insists on `ipps`, a TLS stage comes first (above).
3. **What turns a document into something a printer takes.** CUPS alone converts nothing to raster. Either
   programs hand in PDF or JPEG and printers that take them are the supported ones, or a renderer is ported
   (cups-filters' `pdftoraster` needs Poppler or Ghostscript: GPL, so fetched and built, never copied; or a
   small raster writer of RIO's own through libcups's `cupsRasterOpen`, with `rastertopwg` after it).
4. **The signature** of the source tarball is unchecked (above): the sha256 is pinned against GitHub's own
   digest only.
5. **GTK's print dialog** needs GTK rebuilt with its CUPS print backend (`-Dprint_backends=cups,file`, against
   this stage's headers and `cups.pc`), which is a change to `build_gtk_musl.sh`, outside this port.
