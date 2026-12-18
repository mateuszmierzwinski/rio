# QMC — roadmap

What QMC and `qmcd` are not yet, in the order it matters. §1 is first
because it is not a feature: it is a hole that is open right now.

---

## 1. Security: QMC and qmcd are unauthenticated and unencrypted

**This is the state today, and it is a serious hole.** It is written here
plainly rather than softened, because the two things that make it tolerable
— one board, one bench LAN — are circumstances, not properties of the
software, and circumstances change by somebody plugging in a cable.

### What an attacker can do today

Anyone who can send a TCP packet to the board's port — any machine on the
LAN, anything on the Wi-Fi, anything that has got as far as a router — can,
**with no credential of any kind**:

- **Read the board's state at will**: its name, the daemon's uptime, the
  temperature of the die, the processor count, and whatever metrics are
  added next. There is no rate limit, so they can do it continuously.
- **Watch it over time.** A temperature trace and a busy-percentage trace
  are a side channel: they say when the machine is working, what it is
  doing and when nobody is using it. For a build machine they leak the
  build schedule; for anything cryptographic, timing and thermal traces
  are a published attack class in their own right.
- **Learn that the board exists and what it is.** `visionfive2`, a
  from-scratch kernel, a daemon that is not Linux's — that is
  reconnaissance, and it is handed over to the first port scan.
- **Watch it off the LAN too, if anyone ever forwards the port.** Nothing
  in the daemon would notice or object.

And on the console's side, the inverse: **anyone who can answer for the
board can feed QMC anything.** Whoever wins the race to the port — ARP
spoofing, a DHCP lease, simply booting a machine at that address while the
board is off — decides what the operator's screen says. They can report a
plausible 42 °C while the board cooks, or push text at the terminal. The
hostile-data path is hardened and tested (`test/cve`: escape sequences
cannot reach the terminal, bodies are bounded, strange documents are
refused), **but the console cannot tell a board from an impostor at all**,
because nothing identifies either end to the other.

What an attacker **cannot** do today is change anything: the API is
read-only, it has exactly two endpoints, every method but `GET` is refused,
and no request can choose a file to read or a command to run. The CVE suite
pins all of that, so **the day a configuration endpoint is added those
tests fail** — which is the point of them. That is a bound on the damage,
not a defence, and it disappears the moment §3 is built.

### What is required before this is acceptable anywhere but a bench

In the order they must be done, because each one is useless without the one
before it:

1. **Transport security — TLS, or an equivalent.** Without it every other
   measure is theatre: a bearer token over plain HTTP is a token anyone on
   the path can copy and replay, and an authenticated session over plain
   HTTP can be hijacked packet by packet. The board has no clock and no
   certificate store, which rules out ordinary PKI and points at either
   **mutual TLS with a pinned certificate on each side** (one key pair per
   board, generated at install and pinned in the console's settings) or a
   **modern noise-style handshake over the raw socket** with the same
   pinned-key model. Pinning rather than a CA is the right trade here: there
   is no directory, no revocation and no clock to check an expiry against,
   and a pinned key is checkable without any of them. **Either way the
   board's private key is a file on an SD card**, so the threat model must
   say out loud that physical possession of the card is possession of the
   board's identity.
2. **Per-user authentication, and identities that are not shared.** Not a
   single shared secret in a config file: one credential per person or per
   tool, each revocable on its own, with the console holding its own and
   never a board's. On a kernel with no user database and no password
   hashing to speak of, the honest shape is **asymmetric**: the console
   proves possession of a key, the daemon holds a list of authorised public
   keys, and nothing secret is ever sent. That also removes the brute-force
   surface instead of mitigating it. The monorepo's own SSO is **not** the
   answer for the board: an OIDC relying party needs a clock, a CA set and
   outbound HTTPS, none of which the board has. It *is* a reasonable answer
   for a future multi-board gateway that fronts several daemons, and that
   distinction should be made deliberately rather than by drift.
3. **Authorisation per API, not per connection.** The moment there is
   anything but reading, "authenticated" stops being the question and "may
   *this* caller do *this*" starts. Read, configure and act should be
   separate rights, checked in the controller — the one place every request
   passes through — and defaulting to refusal, so a route added without a
   right declared is unreachable rather than open. A read-only observer is
   the common case and must be expressible.
4. **An audit trail.** Every authenticated action, with who, what, when and
   from where, written where the actor cannot erase it. Today the daemon
   logs nothing about its callers at all, which means an intrusion leaves
   no trace whatsoever — and that gap is precisely why it would never be
   noticed. Note the board has no real-time clock (§2), so until it has one
   an audit record can only carry an uptime; the ordering is honest, the
   wall-clock time is not, and a log that implied otherwise would be worse
   than one that admits it.
5. **Bounds and quotas that survive an authenticated attacker.** The
   existing bounds protect against an anonymous one; authentication does
   not make a caller trustworthy. Per-caller rate limits, and a connection
   budget, so one credential cannot monopolise a daemon that serves one
   connection at a time.

### What is already done, so that it is not re-litigated

Honest accounting, because "we will secure it later" is how nothing gets
secured: the hardening that *can* be done without authentication is in
place and tested in `test/cve`.

- No request can make the daemon read another file, run a command, or
  change what is measured: there is no path, name or parameter in the API
  at all, and the files are fixed by flags at start-up.
- Every method but `GET` is refused, before the path is even looked at —
  so probing with `POST` learns nothing about which endpoints exist.
- Request line, header length, header count and target length are all
  bounded structurally, and a body is never read.
- Every connection carries a deadline, so a silent client costs one
  timeout rather than the daemon's availability.
- No version, `Server` or `Date` header reaches an anonymous caller
  (Rule 28.3), and no refusal quotes the request back — so neither the
  reply nor a log is a place a caller can write.
- A second request pipelined behind the first is never executed, and CRLF
  in a target cannot inject a header.
- Remote text is drawn through `termkit`, which maps control bytes to
  spaces and bidirectional overrides to a mark, so a hostile board name
  cannot drive the operator's terminal.
- The console bounds what it reads from a board and refuses a document from
  another API version.

### Until then

Run it on a bench LAN, do not forward the port, and treat everything the
console says as **unauthenticated hearsay from the network** — including
when it says the board is fine. The daemon prints the warning on its own
start-up line and the console carries it in the About box, deliberately: a
daemon nobody meant to expose is exposed by somebody who did not read this
file.

---

## 2. The kernel-side `/proc` files that real CPU and memory figures need

`minikern` has `/proc/thermal`. These are what the other rows need, in the
order they would pay off. Each one is a file in the kernel's `procfs`
(`kernel/src/kernel/procfs.c`, which already
takes 16 of them and already lists `/proc`); nothing in QMC has to change
to pick them up, because every source is already wired and already reports
exactly which file it is missing.

| File | Fields QMC reads | What it unlocks | Note |
|---|---|---|---|
| `/proc/meminfo` | `MemTotal:`, and `MemAvailable:` or `MemFree:`, in `kB` | `mem.total_bytes`, `mem.used_bytes`, `mem.used_percent` | the kernel knows both: the frame allocator's total and free counts. `MemAvailable` is preferred and `MemFree` is the fallback — a kernel with no page cache to reclaim can report them equal and say so |
| `/proc/stat` | one line `cpu <user> <nice> <system> <idle> <iowait> …`, in ticks | `cpu.busy_percent` | **at least five numbers**, because idle is the fourth and iowait the fifth and QMC counts both as idling. Per-hart `cpu0…cpu3` lines are read and ignored today, and would become per-processor rows later. The tick's length never matters: the figure is a difference between two readings |
| `/proc/uptime` | seconds since boot | the board's uptime, instead of only the daemon's | the daemon's uptime is all that is reported today, and it is labelled as the daemon's; a board that has been up for days behind a daemon started a minute ago currently looks freshly booted |
| `/proc/loadavg` | the three averages | a load row, and the beginning of §4's charts | the scheduler has the run queues; this is the cheapest real scheduler metric |
| `/proc/cpuinfo` | the usual per-hart lines | what the processors *are*, beside how busy they are | `cpu.count` already works (the kernel's answer to the runtime), so this is description rather than measurement — worth the least of the five |

Two things worth stating because they are easy to get wrong from this side:

- **The format QMC already parses is lines of `key: value`**, exactly as
  `/proc/thermal` writes them, and `MemTotal: 16318656 kB` is that shape.
  A new file in that shape needs no new parser.
- **`temp_millidegrees: unreadable` is already handled**, and the handling
  is the model for the rest: a field whose value is not a number is
  reported as unavailable *with the sensor's own words*, never as zero. A
  memory file that cannot answer should say so the same way rather than
  writing `0`.

---

## 3. Configuring the OS — and why it is behind §1

The operator's own list: "configuring the OS, load, tasks running, charts".
Configuration is the one that changes the security calculus completely,
because today the worst an attacker can do is read.

Nothing that writes should be built before §1's first three items exist.
When they do, the shape is already set: a route is a named struct in the
controller's table, so a `POST /v1/config` would be one more entry — with a
right declared, refused by default, and an audit record (§1.4) per call.

The honest first candidates, smallest blast radius first: the daemon's own
settings (which files it reads, its interval), then the kernel's command
line for the *next* boot, then anything that acts on the running machine.
The last of those — a reboot, a power-off — is where an authorisation bug
stops being a disclosure and starts being a machine nobody can reach.

---

## 4. Load, tasks and charts

- **Load** — needs `/proc/loadavg` (§2). A row, and then the first series.
- **Tasks running** — needs a `/proc` file the kernel does not have at all
  yet: a list of threads with their states. The scheduler has the data; the
  file is the work. QMC's side is a new section and, eventually, a list
  widget — `termkit`'s `ui.List` already scrolls and selects, so the
  console does not need a new widget kind for it.
- **Charts** — a sparkline per metric over the last few minutes. The
  console already keeps the arrival time of each reading, so the missing
  piece is a ring of recent snapshots and a drawing function. Worth noting
  what it must *not* do: a chart whose gaps are drawn as zeroes would undo
  the whole point of §0's honesty rule, so a missing reading must be a gap
  in the line and an unreachable board must be a visible break in it.

## 5. Smaller things, in no particular order

- **Several boards at once.** The console watches one. `F3` switches
  between them, which is enough for one board and not for three. The link
  state is already a struct per board in all but name.
- **A `-watch` mode for scripts.** `-once` prints one reading; a mode that
  prints a line per interval would make `qmc` usable in a pipe.
- **Packaging (Rule 27).** `qmc` is a tool a person installs, so it should
  ship an RPM eventually. Deliberately not done yet: `$MONOREPO/RPM.md`
  §27.7 says to validate `rpmbuild` on the machine *first*, and packaging
  an unfinished tool is work that has to be redone.
- **A deployment bundle for the board (Rule 26).** `qmcd` is a service, but
  the board has no systemd and no nginx — `minikern` loads one program —
  so the `deploy/lan-http/` shape does not fit it. When the kernel grows
  `fork`/`exec` and something that starts programs at boot, this becomes a
  real question; today "copy the binary and run it" is not a shortcut, it
  is the whole of what the platform offers.
