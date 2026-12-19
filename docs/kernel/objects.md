# Named kernel objects (plan K1)

Every kernel object — thread, process, area, device, IRQ handler, and later GPU contexts and queues — carries
a **name** and an **id** in one registry, so that KDL (K3) can list everything that exists and say what each
thing is. The idea is BeOS/Haiku's (`docs/gpu/GPU_BRINGUP_TASKS.md`, K1); nothing here adds a syscall or a
userland API.

## What an object is

```c
struct kobject {
    uint32_t id;      /* 0 = not registered */
    uint16_t type;    /* enum kobject_type */
    uint16_t flags;
    uint32_t owner;   /* pid of the owning process, 0 = the kernel */
    char name[32];    /* NUL-terminated, at most 31 bytes, printable */
};
```

The `struct kobject` is **embedded** in the object it names (a thread slot, a `struct uproc`, an area), not
allocated beside it. Registering cannot fail for want of memory, and the object's lifetime is the
registration's.

## The registry

- **A fixed table of 8192 slots** (`KOBJ_SLOTS`), pointers to the embedded headers. That is 64 KiB of
  pointers. It covers the scheduler's 512 threads and 256 processes with room for the areas the GPU driver
  will make (firmware sections, page tables, buffer objects). A full table refuses the registration
  (`id` 0) and **counts it** (`kobject_stats().registry_full`). It is never silent: a lost name is a bug
  report, not a hang.
- **Ids are `generation << 13 | slot`.** Each slot's 19-bit generation increments when the slot is freed,
  so an id names one object for the boot: a stale id held by KDL or by `/proc` finds nothing, never the
  next tenant of the slot. Id 0 is never issued.
- **Lookup by id is O(1)** (the slot is in the id). Iteration is in slot order, optionally by type, through
  a callback that can stop early.
- **Locking:** every call is made under the kernel lock, as is every other change to scheduler and process
  state in minikern (one kernel lock, `kernel/CLAUDE.md` §1). KDL reads the table with every other hart
  parked (K3.3), so it needs no lock and may not take one.

## Names

- **Truncated, never refused:** a name longer than 31 bytes is cut. The registry's job is to label
  things, and a missing label helps nobody.
- **Printable only:** a byte below 0x20 or 0x7f is stored as `?`. Names reach a UART (KDL) and `/proc`,
  and a name chosen by a program (`prctl(PR_SET_NAME)`, `/proc/self/task/<tid>/comm`, K1.3–K1.4) must not
  carry escape sequences to either.
- **Defaults:**
  - a process and its threads take the exec basename (Linux's `comm`, which minikern already keeps in
    `struct uproc.name`);
  - kernel threads, areas, devices and IRQ handlers take a descriptive name at creation: `pvr_fw_heap`,
    `pvr_irq`, `nvme0_sq`.

## Types

| Type | What | Named by |
|---|---|---|
| `KOBJ_THREAD` | a scheduler thread | exec basename; `prctl`; `/proc/self/task/<tid>/comm` (K1.2–K1.4) |
| `KOBJ_PROCESS` | a `struct uproc` | exec basename (K1.2) |
| `KOBJ_AREA` | a memory area (K2) | its creator |
| `KOBJ_DEVICE` | a driver instance | its driver (`nvme0`, `dwmac1`, `pvr0`) |
| `KOBJ_IRQ` | an interrupt handler | its driver (`nvme0_irq`, `pvr_irq`) |
| `KOBJ_GPU_CONTEXT`, `KOBJ_GPU_QUEUE` | reserved for track C | the pvr driver |

## What it is not

- **Not a handle table for userland.** Programs never see these ids. `/proc` shows names in Linux's formats.
- **Not reference counting.** An area's refcount (K2) is the area's. The registry only records that the
  object exists and what it is called.

## Files

- `kernel/src/core/kobject.h`, `kobject.c`: the registry. It is pure and has no `arch/` include, so it is
  host-tested in `kernel/test/kobject_test.c`.
- Threads and processes embed their header since 2026-12-19 (K1.2: `sched.c`, `uspace.c`); a thread starts with its
  creator's name, `execve` gives it the program's, `prctl(PR_SET_NAME)` its own (K1.3). Interrupt handlers are named where
  they register (`struct irq_handler.name`, required), character devices by their node (`kernel/chardev.h`), block
  volumes by `/dev` name (K1.5). Kernel threads are named when they start
  (`sched_start_kernel_thread`, C0.3); an interrupt's thread has its source's name (`kernel/irqthread.h`). Areas take theirs when K2 makes them.
- `/proc/kobjects` lists them all, one a line: id, type, owner's pid, name. `/proc/.../comm` is K1.4.
