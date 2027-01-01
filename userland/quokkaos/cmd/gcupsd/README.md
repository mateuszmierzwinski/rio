# gcupsd: RIO's print service

Plan E5.7. Matt, 2026-12-31: "Port CUPS to Golang and make it system service with proper drivers for IPP printers. We
need to support CUPS drivers but without dragging C-oriented unix server. Make it 'gcupsd'."

It does what cupsd does for a desk: keeps the printers and the jobs, answers programs in IPP on the machine's own
address (so the tools people know from CUPS work), and sends each job to its printer in a format the printer takes.
It is written from the IPP and PWG documents; no CUPS code is in it. The earlier cross-build of CUPS itself
(`docs/printing/cups-port.md`) is kept as a record and is not installed.

| Part | Where | What it does |
|---|---|---|
| IPP messages | `internal/ipp` | RFC 8010 messages written and read, with limits on what is taken. Pure. |
| Raster pages | `internal/raster` | PWG Raster and Apple URF pages written; a picture fitted on a page. Pure. |
| The service | `internal/printing` | Printers, the queue, the drivers, a job sent and followed. No HTTP, no files. |
| The door and the files | this directory | IPP over HTTP on 127.0.0.1:631 (Gin), the printers' file, the spool, HTTP to printers. |
| The tools | `cmd/lp` | `lp`, `lpstat`, `lpadmin`, `cancel`: one program by four names, each speaking IPP to the service. |

## Use

```
lpadmin -p desk -v ipp://192.168.1.50/ipp/print     add a printer (root); the first one is the default
lpadmin -d desk                                      choose the default        lpadmin -x desk   remove it
lp photo.jpg            lp -d desk -t "A title" page.png         print files (or standard input)
lpstat                  lpstat -o -W completed                   the printers and the waiting jobs; the ended ones
cancel 12                                                        end a job that waits
```

System Settings > Printers does the same with buttons, and prints a test page. Pictures > File > Print prints the
picture that shows.

## Drivers

`lpadmin -m <driver>` names one; `everywhere` when none is given.

| Driver | For | What it sends |
|---|---|---|
| `everywhere` | Printers that need no maker's driver: IPP Everywhere, Mopria, AirPrint | It asks the printer what it takes. A JPEG or PNG picture becomes one A4 page of PWG Raster (URF for a printer that takes only that), at 300 dots an inch when the printer takes it, turned to fill the page, grey when it has no colour. A document the printer lists (PDF on printers that take PDF, raster made elsewhere) is sent as it is. |
| `raw` | A printer whose language the program already speaks | The document as it came. |

A CUPS driver in the old sense is a PPD file with filter programs in C; those are not run here. A driver here is a Go
type behind the `Driver` interface, listed by name in `printing.Drivers()`: a maker's raster language is added as one more.

## Files

| Path | What |
|---|---|
| `/etc/rio/printers.conf` | `default=<name>` and one `printer=<name> <driver> <address>` a line. The service writes it. |
| `/var/spool/gcups/` | Waiting documents, readable by root alone, removed when a job ends. |
| `/run/gcups/admin` | The administrator's word: made anew at each start, readable by root alone. `lpadmin` run by root sends it. |

## What it will not do, on purpose

- **It listens on this machine's address only** and has no discovery listener. (cups-browsed took printers from any
  packet on the network: CVE-2024-47176.) `-listen` refuses any address that is not loopback.
- **What a printer says of itself is never written to a file and never run.** Formats are kept only when they are
  media types, numbers only within reason, text only as printable characters. (CVE-2024-47076, -47175, -47177.)
- **Adding, removing and choosing printers needs the administrator's word**, compared whole. (CVE-2022-26691.)
- **A printer is not followed elsewhere**: a redirect from a printer is an error, so a document goes only where the
  administrator said.
- **Limits**: a message's attributes 1 MiB, a document 256 MiB, 200 waiting jobs, 32 printers, a picture of 120 million
  dots at the most.

`cve_test.go` here and in `internal/printing` tries each of these as an attacker would.

## Checked, and not

Checked on the board (2026-12-31): the service starts at boot; `lpstat` and `lpadmin` work; a PNG picture handed to
`lp` was made into PWG Raster (807 KB of PNG became 35 KB of raster) and taken by a second copy of the service standing
in for a printer, and the job was followed to its end; System Settings' "Print a test page" put a job in the queue.

**Not checked: a sheet of paper.** The house's printer did not answer discovery that night, and a page is Matt's paper
and ink. The raster formats are written from their documents and read back by the tests' own reader; no printer has
read them yet. URF in particular is written from what is publicly known of it.

## Not built

- Finding printers by themselves (DNS-SD): a printer is added by its address.
- `ipps` (TLS to the printer), passwords for printers.
- PDF made into raster (a PDF prints only on a printer that takes PDF), text files, more than one page a job from a
  picture, paper other than A4, copies, two sides, print options.
- PPD files and CUPS's filter programs.
