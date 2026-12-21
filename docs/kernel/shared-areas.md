# Named shared areas — areas exposed to programs (plan X1.4)

Status: **design note for Matt's approval**, 2026-12-21. Needed first by the sound server (E3.2), then by the display
server (`docs/gpu/display-server-draft.md` §4).

## 1. What Matt asked for (2026-12-21)

> Do X1.4 first with enclaves-like sharing (yes we don't have TPM to handle that) so that kernel needs to know where
> IDs point. Two or more apps need to share same ID, for example `core.servers.audio.playback`. Those can be
> hardcoded or assigned by script/user on installation.

So:
- a **name**, not a number handed round, is what programs meet at;
- the **kernel** holds the table of names, and says who may attach to each;
- **enclave-like**: what may attach is decided by *which program it is*, not by who asks politely. There is no TPM to
  attest anything, so the kernel's own measurement of the program stands in for one;
- names are **fixed in the system** (`core.*`) or **added at installation**, by a script or by the user.

## 2. The model

A **named area** is an area (K2, `docs/kernel/areas.md`) that the kernel owns and gives a name from the policy. It is
made, zeroed, when its policy entry is loaded, and lives until the entry is removed and the last mapping is gone. It is
BeOS's `create_area` / `clone_area`, with the clone decided by the kernel's policy rather than by knowing an id.

| Part | What it is |
|---|---|
| Name | `[a-z0-9]` words joined by `.`, `-` or `_`, at most 63 bytes: `core.servers.audio.playback` |
| Size, cache | fixed by the policy: up to 64 MiB, cached (uncached only for a device that needs it, later) |
| Members | the programs that may attach, each with its access: read-write or read-only |
| Owner | the kernel. No program's exit takes it away, so a server that restarts finds its programs' memory still there |

## 3. Who a program is: the kernel's measurement

There is no TPM, so nothing outside the kernel can vouch for a program. Instead, as an enclave's measurement does, the
kernel identifies a program by **what it executed**:

- **The path** the program was started from (`/proc/<pid>/exe`), and **the SHA-256 of that file's bytes**.
- The hash is taken **at the first attach**, not at every `exec`: a Go program is around 10 MB, and hashing every
  start would cost every program, not just the few that attach. It is cached per file (device, inode, size, change
  time), so later attaches cost a table lookup. Long hashing lets others have the kernel lock between pieces (the K4
  rule).
- **A program whose file changed after it started is refused**: what it runs can then no longer be told from what the
  file holds. The kernel notes the file's change time at `exec` and compares.
- A member can be given **by path only** (no hash), for development. It is weaker, and `/proc/areas` says so on that
  line.

Root is trusted: root writes the policy. Nothing here protects a program from root, and nothing pretends to.

## 4. The policy: where names come from

The kernel reads no files itself. The policy reaches it through one root-only file, **`/proc/areas/policy`**, one
line an entry:

```
area core.servers.audio.playback size=1M rw=/usr/sbin/soundd@sha256:<64 hex> rw=/usr/lib/rio/audio/pcmplay@sha256:<hex>
area core.servers.audio.playback.debug size=64K ro=/usr/bin/audiotop
drop core.servers.audio.playback.debug
```

- **`/etc/rio/areas.d/*.conf`** holds the entries, one file a package. The system's own names (`core.servers.*`) ship
  in `core.conf` in the root filesystem. An installer drops its file there.
- **`areactl`** (a small Go tool) turns the files into lines, puts each program's hash in from the file as installed,
  and writes them. It runs at boot (an OpenRC service, `areas`, before the servers), and again with `areactl reload`
  after an installation.
- A line that does not parse is refused whole, with nothing changed. A name that exists keeps its memory when its
  members change (the server's state survives a reinstall of a client). A size change is refused while it is mapped.
- **`/proc/areas`** lists every name: size, members, access, how many are attached, and whether each member is
  measured or by path.

## 5. What a program does

```c
int fd = open("/dev/area/core.servers.audio.playback", O_RDWR);   /* the kernel checks the policy here */
void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
close(fd);                                                          /* the mapping holds the area */
```

- **`open` is the attach.** It refuses with `EACCES` a program that is not a member, one that asks to write where it
  may only read, one whose hash does not match, and one whose file changed after it started; `ENOENT` for a name that is
  not there.
- `mmap` maps it whole or in part, never past its end and never executable. A forked child keeps the mapping, as it
  keeps any shared mapping.
- No new system calls: the private extension range is X1.5's. A C library or Go program uses `open` and `mmap`.

## 6. Waking the other side: shared futexes

The rings in an area are lock-free; what a reader needs is to sleep until there is something to read. Today a futex is
private to an address space: (page-table root, virtual address). Two programs that map the same area at different
addresses never find each other's futex.

- A futex **without `FUTEX_PRIVATE_FLAG`** on an address inside a shared mapping of an area is keyed by **(area id,
  offset)**, so every program attached finds the same one. Linux keys a shared futex the same way, by what it is mapped
  from.
- Everything else keeps the key it has. musl's and Go's own futexes stay as they are (both pass the private flag, or
  live in private memory), so the Go gate's programs see no change.

## 7. The sound server on it (E3.2)

`core.servers.audio.playback`: one area, the server read-write, players read-write.

- A header (version, the server's rate and period), then **16 stream slots**, each a ring of float32 or s16 frames
  with its write and read counters, its format, volume and state, and a futex word. A player takes a free slot with a
  compare-and-swap, writes its frames, and wakes the server when the ring was empty.
- **Isolation between players is not enforced inside one area**: a member could write another's slot. Players are
  members only by the policy, so this is a trust the installer gave. A per-program name
  (`core.servers.audio.stream.<app>`) is the step to take when that is not enough, and the same code serves it.

## 8. Security (to be the CVE tests, `kernel/test/cve` and on the board)

From the attacker's side, each a refusal: a non-member's `open`; a member asking for more than its access; a program
whose file was replaced after it started; a renamed copy of a member's binary (path differs) and a different binary at
a member's path (hash differs); `/dev/area/../` and other names outside the grammar; a policy line from a non-root
writer (`EPERM`), with an over-long name, a size of 0 or past the cap, or garbage after a valid prefix; `mmap` past the
end or with `PROT_EXEC`; a mapping kept after its name is dropped (it stays memory of its own, as the ring of
`/dev/pcm0` does); and a futex on one area never waking a waiter on another. The class: shared-memory IPC's (System V
`shm` permission bypasses, Android `ashmem` mapping-after-unpin bugs, `memfd` seal bypasses), and named-object
squatting (a program creating a name before the server does: here only the policy makes names, so there is no race to
create one).

## 9. How it is verified

1. Host tests: the policy line parser and the name grammar, positive and hostile; the futex key choice.
2. The board: two programs attach to one name and see each other's writes; one waits on a shared futex and the other
   wakes it; every refusal of §8; and the Go gate green.
3. Then E3.2 uses it, and the display server after.

## 10. Decisions for Matt

1. **Identity: the path plus the SHA-256 of the executable**, measured at the first attach and refused if the file
   changed since `exec`. Path-only members allowed for development, marked as such?
2. **The policy in `/etc/rio/areas.d/*.conf`, loaded by `areactl`** at boot and after installs, through the root-only
   `/proc/areas/policy`?
3. **`/dev/area/<name>` with `open` + `mmap`** as the whole interface, no new system calls until X1.5?
4. **The kernel owns a named area** from the loading of its entry until the entry is dropped and the last mapping goes,
   so a server's restart keeps its programs' memory?
5. **Shared futexes keyed by (area, offset)** for futexes without the private flag in such mappings?

## 11. As built (2026-12-21)

Matt approved §10 in the panel without comment; it was built as written, with these differences, each for a reason:

| Part | Where | As built |
|---|---|---|
| The policy's grammar | `kernel/src/core/areapolicy.{c,h}` | as §4, pure C; `kernel/test/cve/areapolicy_cve_test.c` in `//kernel:cve` |
| The table, the devices | `kernel/src/kernel/namedarea.{c,h}` | up to 16 names; `/dev/area/<name>` (0666: the policy decides, not the bits); a device stays once made, so a dropped name answers ENOENT until loaded again |
| **The policy's way in** | `/dev/area-policy` (0600, root) | **not `/proc/areas/policy`**: a `/proc` write is copied into 64 bytes on the kernel stack, and a line may be kilobytes. A device takes a line a write, up to 8 KiB, on the heap. `/proc/areas` lists the names, as designed |
| Who a program is | `namedarea.c`, `sys_proc.c`, `xfsmount_identity` | its executable's path, **and its inode and size as at `exec`** (the inode's change time is not parsed: the inode struct's frame budget forbids it), **and the file owned by root and writable by root alone**, so only root, trusted by design, could change it in place; measured members' SHA-256 taken at the first attach and cached per inode and size. A file not on an XFS volume has no inode here, so its program is never a member |
| Read-only members | `namedarea.c` | open O_RDONLY only; the mapping code already refuses a writable mapping of a read-only descriptor |
| Shared futexes | `sys_thread.c`, `sched.c`, `futexop.c`, `areafile_of` | a futex without FUTEX_PRIVATE on a word in an area's mapping is keyed by (the area, its offset + 4). Wait and wake; a requeue keeps the address-space key |
| Hashing | `xfsmount_hash_file` | lets others have the kernel lock between its 64 KiB pieces (K4): a 10 MB program is 160 pieces, not one hold |
| `areactl`, the service | `userland/quokkaos/cmd/areactl`, `internal/areas`, `internal/adapters/areafiles`, `userland/rootfs/etc/init.d/areas` | `.conf` members are written plainly and measured as installed; `!bypath` keeps one by path |

**On the board** (`tests/areas/run_on_board.sh`, kernel s25n): a read-write member attaches, maps and writes; a read-only
member, a different program at its own address, reads it; it is refused writing and a writable mapping; a non-member, a
group-writable copy of a member and a member whose hash is wrong are refused; a shared futex in the area wakes the other
program (1 woken); a mapping past the end and an executable one are refused; a non-root process cannot open the policy;
a malformed line is EINVAL; a name dropped while mapped leaves the mapping as memory and refuses new opens.
