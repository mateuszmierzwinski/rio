# The hibernation plan (S1.1)

On command, minikern writes memory and every program's state to a file and powers off; the next boot finds the file
and carries on from it. Matt asked for this on 2026-12-20: "hybrid sleep" at first, then narrowed to hibernation as a
function of the kernel, with no suspend-to-RAM for now. **Nothing here is built until Matt approves it.** Status lives in
`docs/plan/devplan.csv`, not here.

minikern has no hibernation today. What it has that this builds on: swap (a file's blocks resolved once and then
written as blocks), the XFS log checkpoint and clean unmount record, SBI power-off, and a bring-up for every device.

## 1. Facts the design rests on

1. **The board's firmware cannot help, and need not.** OpenSBI 1.6 offers no system suspend (no SUSP extension;
   measured 2026-12-20), and neither upstream nor StarFive's fork has a JH7110 suspend driver. Hibernation needs only
   what a boot already has: power-off (SBI SRST, as `poweroff` uses today) and SBI HSM to start harts. **Nothing here
   writes the PMIC.**
2. **Linux does it the same way** (RISC-V `hibernate.c`, 6.4, written by StarFive). Pages are saved; on resume, an
   ordinary boot loads them and a small piece of code on a temporary page table copies them home. Only the same kernel
   build may restore an image. On this board one user found Ethernet dead after a resume, because the GMAC was not
   reset; our drivers start every device from nothing (§2.5).
3. **The image file needs no filesystem write path.** `xfsmount_map_file` resolves a fully allocated file's blocks once,
   which swap uses today; after that the file is only overwritten, which changes no metadata.
4. **The timer restarts from 0 at every boot.** A restored kernel would see its clock jump back by however long it ran
   before. The booting kernel's reading is handed over and the difference is added, so the monotonic clock goes on
   forward and the wall clock is set again (from `minikern.time` or `timesyncd`).
5. **Swapped-out pages stay in the swap file**, and the saved page tables point at their slots. Restoring is correct
   only if the swap file is the one they point into and nobody wrote it meanwhile, so no boot may enable swap before it
   has decided about the image.

## 2. The design

### 2.1 The interface

As on Linux: `echo disk > /sys/power/state` hibernates, and `/sys/power/disk` chooses what follows (`shutdown`, the
default, or `reboot`, which tests a restore without the relay). QuokkaOS gets a `hibernate` command; both are root only.
The image is `/hibernate` on ROOT, made once with `dd`, mode 0600, root's. `minikern.resume=<path>` names another file,
and `minikern.noresume` boots normally and forgets the image.

### 2.2 Hibernating

1. **Programs are frozen** at a safe point: each thread stops at its next return to user space, and a thread inside a
   call finishes it, holding nothing (`sched_hold`). There is a deadline; a thread that does not stop is named, and the
   kernel refuses to hibernate.
2. **Filesystems are synced**: every volume's log is checkpointed and its unmount record written. From this moment the
   disk is clean, so a boot that does not restore loses nothing.
3. **Devices are made quiet**: the GPU's firmware is put to sleep, the display frozen, NVMe flushed, network rings
   stopped.
4. **The snapshot**: harts 2 to 4 are stopped (SBI HSM); the last one, with interrupts off, copies every used frame
   into free frames. Nothing can change memory while it copies, so the snapshot is exact. The writing that follows
   cannot spoil it. It needs as much free memory as is used, after clean file cache is dropped; when there is not
   enough, hibernation is refused, with the numbers.
5. **Devices start again**, the copy is written to `/hibernate` through its mapped blocks, and a **header goes last**:
   magic, kernel build id, the root volume's log position, page count, the restore page, and a CRC for each chunk and
   for the header. Then power-off.

### 2.3 Restoring, at boot

1. Early, before anything writes a disk and before swap: ROOT is read **without mounting it read-write** (no log
   replay, no repair). `/hibernate` is found and its header checked.
2. The image is refused, and the boot goes on normally saying why, when any of these hold:
   - a different kernel build;
   - a bad CRC;
   - a page outside RAM or over firmware memory;
   - a log position not the volume's;
   - a truncated file.
3. A refused or forgotten image has its header cleared before ROOT is mounted read-write. A stale image is never
   restored over a disk that changed.
4. The pages are read into frames this boot does not use. A **trampoline**, in a page the saved kernel left free (named
   in the header, checked against RAM), copies them home on a temporary page table and jumps into the saved kernel, which
   returns from its snapshot call told "restored".

### 2.4 The saved kernel carries on

1. The clock offset is applied (§1.4).
2. The PLIC and the timer are set up again, and the other harts are started.
3. Every device starts from nothing (§2.5).
4. The header is cleared.
5. Programs are thawed.

What survives: programs, their memory, their open files and their working directories. What does not: TCP connections,
as dead as the peer made them meanwhile; a DHCP lease, renewed; the GPU's jobs in flight, lost as at a GPU reset, which
programs are told about.

### 2.5 Devices from nothing

Each driver gets a `restart` port that runs its bring-up again over its own memory: NVMe (queues created anew), GMAC
(reset, rings rebuilt, the PHY again), the UART, xHCI, SD, the display, and the GPU (firmware loaded again).
**Proposed for the first version:** hibernation is refused while a program has the GPU open, and the GPU is simply
switched on again later (§5 question 3).

## 3. How it is proved

- **Host tests** for the pure parts: the image format and every check of §2.3, the page list, the clock offset, the
  freezer's states. **Hostile images get tests and a fuzzer** (`gen_fuzz_c.sh`): an image is untrusted input until
  checked, and its parser is total.
- **A host tool**, `tools/hibimg`, reads an image and says what is in it, for the tests and for anyone looking.
- **On the board, without a person**, with `/sys/power/disk` set to `reboot`:
  - a Go program counting, and a musl one with a file open and data in a pipe, hibernated and restored, carry on with
    nothing lost; 20 rounds;
  - then a power cut by the relay after hibernating, and a boot that restores;
  - a stale image (the disk written meanwhile) is refused, and a different build is refused;
  - the Go gate passes after a restore.
- **Every kernel deployed passes the Go gate**, and each step is scanned with Binnacle before its commit.

## 4. The steps

Proposed rows under S1, added to the plan on approval.

| Row | Step | Done when | Size |
|---|---|---|---|
| S1.2 | The image format and its checks, `tools/hibimg`, host tests and fuzzer | every check of §2.3 refuses its hostile image; the fuzzer runs 10 minutes clean | M |
| S1.3 | The freezer: programs stopped at a safe point and let go | 1,000 freeze and thaw cycles under the Go gate's load, nothing lost or stuck | M |
| S1.4 | Hibernating: sync, quiet devices, snapshot, write, power off | `hibimg` reads the board's image and finds every page's CRC right | L |
| S1.5 | Restoring at boot: find and check without writing, trampoline, clock offset, harts | a counting Go program carries on after `reboot` mode; a stale image is refused | L |
| S1.6 | Devices from nothing: NVMe, GMAC, UART, xHCI, SD, display, GPU | each works after 20 restores; network answers ssh; the GPU ladder passes after one | L |
| S1.7 | `/sys/power`, the `hibernate` command, power-off and relay, the full test | 20 rounds with the relay; the Go gate after; Matt's NVMe data untouched outside `/hibernate` | M |
| S1.8 | Hibernate and wake by the power button, by hand (owner: Matt) | seen working | S |

## 5. Questions for Matt

Approving the plan accepts the proposed answers.

1. **The image file's size.** The board has 8 GiB of RAM; only used pages are written, after file cache is dropped,
   and as much again must be free for the snapshot. Proposed: `/hibernate` of 4 GiB, refused with the numbers when
   more is in use.
2. **The image holds all of memory, secrets included** (ssh host keys, whatever programs hold). It is root-only and
   cleared once restored, and not encrypted. Anyone who could forge one could also replace `/boot/minikern.bin`, so it
   adds no new way in. Proposed: accepted, encryption not planned.
3. **The GPU in the first version:** refuse to hibernate while a program has it open. Proposed: yes; restoring GPU
   clients is a later row.
4. **Restore by default:** a boot that finds a valid image restores it unless `minikern.noresume` is given. Proposed: yes.
5. **The interface is Linux's `/sys/power`**, plus the `hibernate` command. Proposed: yes.

## 6. Risks

| Risk | What then |
|---|---|
| A device does not come back from its saved state | it does not try to: every device starts from reset (§2.5), and each one is restored 20 times on its own in S1.6 |
| A frozen thread holds what syncing or the snapshot needs | the freezer waits for holds to end, with a deadline, and refuses, naming the thread |
| A restore over a disk that changed would corrupt it | the header records the log position; any other value means a normal boot, and the image is cleared before ROOT is written |
| The trampoline overwrites itself or the frames it copies from | it uses a page the saved kernel left free, and frames the booting kernel took after its own image, both checked before the copy starts |
| Too little free memory for the snapshot | hibernation is refused with the numbers; dropping clean cache comes first |
| The writing is slow | NVMe reads at 337 MB/s here (its writes are not measured yet), so 4 GiB takes tens of seconds at most; measured in S1.4 |

## 7. Compression (rows S2.1 to S2.3; Matt's request, 2026-12-21)

Matt asked, in conversation, for the image to be compressed and decompressed on the fly. What follows is the design;
the rows say what proves each part.

1. **The codec is our own, in the LZ4 block format** (`core/lzblock.c`, pure). It is written from the published format
   description, not from the reference library: that library is BSD-2-Clause, and this tree takes only MIT. LZ4's format
   is chosen for speed. Memory pages are mostly zeroes, repeated words and pointers, so a fast LZ compresses them well,
   and the U74 has no time to spend on entropy coding while the machine is frozen.
2. **Each 1 MiB chunk is compressed on its own.** A chunk that does not shrink is stored raw. The CRC stays over the
   uncompressed pages, so a restore checks exactly what it loads, as today.
3. **Image format v2** replaces the CRC table with a chunk table:
   - one 16-byte entry a chunk: the CRC, the stored length in bytes (0 = raw), the pages it occupies on disk, and a
     reserved word that must be zero;
   - chunks are stored one after another, each from a page boundary, so a chunk's place is the sum of those before it;
   - the checks: every stored length fits the pages it claims, no compressed chunk claims more pages than raw, and the
     total fits the file.
   The file is never larger than a v1 image's. A v1 image is refused by version (and by build id before that).
4. **Writing**: each chunk is compressed into a buffer reserved with the rest of the snapshot's memory, then written.
   **Restoring**: each chunk is read, decompressed into the safe frames that hold it now, checked by CRC, and only then
   copied into place by the trampoline. The decompressor is the parser of an untrusted file, so it never reads or writes
   outside its buffers for any input, and it must produce exactly the chunk's size; anything else refuses the image as
   a bad chunk.
5. **`minikern.hibraw`** writes raw chunks: the control for size and time.

## 8. GPU clients (row S1.9; Matt's comment in the panel, 2026-12-21)

Matt: "Restore GPU clients too. We need to hibernate when GPU is in use." That replaces §5 question 3's first
version, which refused.

- With programs frozen, the GPU's jobs in flight are given 5 s to end (none can be added: their programs are frozen),
  then the GPU is put to sleep, as it is after 2 s without work: the firmware lets go, and the GPU is halted and
  powered off. Jobs that do not end refuse the hibernation.
- Everything the clients and the firmware own is ordinary memory (buffers, page tables, the firmware's memory), so it is
  in the image. A reboot leaves the GPU as a sleep does: off. The restored kernel needs nothing special: the next job
  wakes the GPU as after any sleep (power, clocks, the firmware run again from its memory), and if that fails the
  driver's reset path takes over, as it does at run time.
- With no client the GPU is switched off, as before.
- Not covered: a job longer than 5 s at the moment of hibernating (refused), and a client mid-way through a GPU reset.
