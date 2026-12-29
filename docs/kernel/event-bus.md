# The system's events as a bus: a design

Status: **a proposal; Matt answered its two main questions in the conversation on 2026-12-28** (section 3 is
rewritten to his answer, quoted there; the names, sizes and steps of sections 2 and 4 to 6 he has not spoken
to). Plan row K9.1. Nothing of it is built; it comes after stage 3 of the lock split, by his order. Asked for by Matt in the
conversation on 2026-12-28; his words are in the row's notes and quoted where they decide something.

## 1. What is asked

> "I would like to have system bus that will be subscribable and read only for system level services. This is
> like events stream from kernel that will send system-wide updates to apps. MQTT-like but without port. I
> assume this will work as shared memory fragment on kernel side so apps can subscribe to and get refresh event
> from kernel. Client library can filter or listen to all updates widely. It's multicast."

Topics are paths with values: `/mount/volumes/<volume>/[size, free, filesystem, mount point]`,
`/hw/sensors/<sensor>/<param>`. What is to be seen on it: USB hotplugging, services started and stopped,
sensors, network interfaces and DHCP addresses, volumes, audio filters, HDMI connected and disconnected, the
resolution: "Everything Kernel knows about". A program gives a function, `kernelEventUpdate(path string,
valueType uint8, value any)`, and a library for C and one for Go without cgo call it.

Why it is worth having: today the panel, System Settings, statsd and the task manager each read and parse
`/proc` files on a timer, once a second or more, whether anything changed or not. With the bus a program
sleeps until something it cares about changes, and then reads the value from memory.

## 2. The shape

One kernel object, `/dev/system_bus`, that a program maps **read-only**. It holds two things:

| Part | What it is | What it is for |
|---|---|---|
| **The topics** | a table, one record a topic: its path, its value's type, its value, when it last changed | the state now. A program that starts, or that slept through a burst, reads here what is true. MQTT calls this a retained message |
| **The changes** | a ring of the last changes, oldest overwritten: which topic, the new value, when, a running number | the stream. A subscriber that keeps up sees every change in order |

A subscriber is a program that has the area mapped and sleeps on one word of it, the running number of the
last change, with a futex wait. A change bumps that word and wakes everybody asleep on it: that is the
multicast. No port, no socket, no file descriptor a subscriber, no system call to read a value. The filtering
("only `/hw/sensors/#`") is the library's, in the subscriber, as asked.

This is the system-information area (`/dev/system_info`, plan K8.4) made into a stream: the same kind of
memory, the same "read it whole or not at all" rule, with a wake added. The wake is a shared futex in an
area, which minikern has (plan X1.4) and libui uses for every window.

### 2.1 A topic's record and a change's record

| Field | Topic | Change |
|---|---|---|
| running number of the change that last wrote it | yes | yes |
| time, nanoseconds of uptime | yes | yes |
| path | 96 bytes, ended | by the topic's place in the table |
| value's type | 1 byte | 1 byte |
| value | 64 bytes | 64 bytes |

Types: none (the topic is gone: a device unplugged, a volume unmounted), boolean, signed and unsigned 64-bit
number, text (up to 63 bytes), bytes (a hardware address). A value that does not fit 64 bytes is not a value
for the bus; it is said as several topics.

Proposed sizes: 512 topics and a ring of 1,024 changes, 224 KiB in all, fixed at boot. A full table refuses
the new topic and counts it; the count is itself a topic.

### 2.2 A subscriber that fell behind

The ring is finite. A subscriber remembers the running number it last saw; when the ring no longer holds the
next one, it has missed changes. It then reads the topic table once (every topic it subscribes to, as it is
now) and carries on from the ring's newest. It is told so (`resynced`), because for a counter "I saw every
step" and "I saw the latest" are different claims. For state (a temperature, a link's speed, whether HDMI is
connected) the latest is what matters, and nothing true is lost.

### 2.3 Reading while the kernel writes

Each record carries its running number twice over, in the manner of `/dev/system_info`'s `changes`: odd while
it is being written. A reader copies a record and takes the copy only if the number was even and the same
before and after. No lock is shared with the kernel, and a reader cannot hold the kernel up.

## 3. Who publishes

Matt, 2026-12-28, to the question of who may publish:

> "Introduce also publish event function so that each service can send multicast by own path(s). Collisions
> are not happening, those are made by app name prefix. Libraries are checking the prefix with current app PID
> app name in system. But anyone can listen. So for example the events of soundd will be
> 'soundd:/audio/volume/change'. Filtering can be *:* to listen to all paths and all apps or in soundd case
> 'soundd:*'"

So a topic's full name is `<who>:<path>`:

| Who | Says | Example |
|---|---|---|
| the kernel | what it knows itself: volumes, sensors, USB, network and DHCP, the display, memory and load | `kernel:/hw/sensors/soc/temp` |
| any program | what only it knows, under its own name | `soundd:/audio/volume/change`, `init:/svc/sshd/state` |

**Anyone may listen**, to everything (`*:*`), to one program (`soundd:*`) or to paths (`kernel:/net/#`).

**A program cannot speak under another's name.** The libraries have a publish function
(`sysbus_publish(&bus, "/audio/volume/change", type, value)`; the program gives the path alone), and the
prefix is not theirs to choose: the kernel writes it, from the name of the program that made the call (the
one `/proc/<pid>/comm` and the task manager show). The library checks the same before it asks, so a mistake
is said at once; the kernel's stamp is what makes it true whatever library, or none, a program uses. Two
programs of one name share a prefix; where that matters (two instances of a server) the path carries what
tells them apart.

The kernel publishes by `sysbus_set_u64("/hw/sensors/soc/temp", 51300)` and its siblings; a program by one
system call that carries the path, the type and the value. A value equal to the one there is not a change
and wakes nobody. A program's topics go when it ends (their type becomes none), so a listener sees a server
leave.

A publisher in the kernel may be in an interrupt (a USB plug, HDMI's hot-plug line). Publishing takes one
short lock of the bus's own and never the kernel lock; the wake of the sleepers is left for the hart's way
out of the interrupt, where the scheduler may be entered.

A program is held to a share of the table (proposed: 32 topics a program, 16 changes a second), so that one
that misbehaves cannot fill the bus for the others; over it, the publish is refused and counted.

### 3.1 The first topics

| Prefix | Topics | Changes when |
|---|---|---|
| `kernel:/hw/sensors/<name>/` | `temp`, `lowest`, `highest`, `label` | the reading moves by half a degree, or 10 s passed |
| `kernel:/hw/usb/<port>/` | `present`, `vendor`, `product`, `class`, `name` | a device is plugged or pulled |
| `kernel:/hw/display/hdmi/` | `connected`, `width`, `height`, `refresh` | the cable, the mode |
| `kernel:/mount/volumes/<volume>/` | `size`, `free`, `filesystem`, `mountpoint`, `label` | mounted, unmounted; `free` when it moves by 1 MiB |
| `kernel:/net/<interface>/` | `up`, `carrier`, `speed`, `mac`, `ipv4`, `prefix`, `gateway`, `dns`, `dhcp` | link, lease, a setting by hand |
| `kernel:/sys/` | `load1`, `memory/available`, `memory/cached`, `processes`, `threads` | once a second while somebody is subscribed |
| `init:/svc/<service>/` | `state` (started, stopped, failed), `pid` | init starts or stops it |
| `soundd:/audio/` | `volume`, `muted`, `filters/<name>` | soundd |

"Everything Kernel knows about" is then a matter of adding a line where the kernel learns a thing. The list
above is the first cut, not the limit.

## 4. The libraries

One for C (`lib/c/sysbus`, linked statically like everything in the userland) and one for Go
(`lib/go/sysbus`, raw system calls for `mmap` and `futex`, no cgo), with the same four ideas:

| | C | Go |
|---|---|---|
| open | `sysbus_open(&bus)` | `sysbus.Open()` |
| subscribe | `sysbus_subscribe(&bus, "kernel:/hw/sensors/#", on_update, ctx)` | `bus.Subscribe("kernel:/hw/sensors/#", onUpdate)` |
| publish | `sysbus_publish_u64(&bus, "/audio/volume", 70)` (the prefix is the program's name, the kernel's to write) | `bus.Publish("/audio/volume", uint64(70))` |
| the function | `void on_update(const char *path, uint8_t type, const struct sysbus_value *value, void *ctx)` | `func(path string, valueType uint8, value any)` |
| wait and deliver | `sysbus_wait(&bus, timeout_ms)` in the program's own loop | `bus.Run(ctx)` in a goroutine, or `bus.Wait(timeout)` |

Filters: `*:*` is everything, `soundd:*` one program's, and in the path MQTT's `+` for one level and `#` for
the rest (`*` alone after the colon is `#`). On subscribing, the function is called once for
every matching topic that has a value now, so a program needs no second way to learn the state it starts in.
In Go, `value` is `bool`, `int64`, `uint64`, `string` or `[]byte` by `valueType`.

`sysbus_wait` is made to sit in an existing loop: libui programs already wait with a timeout, so a window
program calls it with 0 in its loop, or gives the bus's word to the same futex wait. A tool, `busmon`, prints
the stream (`busmon 'kernel:/net/#'`, `busmon '*:*'`), as `mosquitto_sub` does: it is also the test that the two libraries agree.

## 5. What it costs

- A publish: a compare, a copy of under 200 bytes and one atomic add, under the bus's own lock. The wake is
  skipped when nobody sleeps on the word (the count the scheduler already keeps for futexes).
- A subscriber asleep costs nothing. Awake, it reads memory.
- Sensors and `/sys/` are the only topics that move by themselves; they are rate-limited as the table says,
  and `/sys/` is published only while there is a subscriber, as `/dev/system_info` is filled only while mapped.

## 6. Steps

| Step | What | Shown by |
|---|---|---|
| 1 | the table, the ring and the read rule as a pure module with tests; `/dev/system_bus` mapped read-only; the wake | a host test of every order of a write and a read; a board program woken by a change it did not poll for |
| 2 | the C library, the Go library, `busmon` | the same stream printed by both |
| 3 | the kernel's publishers: sensors, volumes, network and DHCP, display, USB | pulling the HDMI cable and a USB stick shows in `busmon` |
| 4 | the publish call for programs, the kernel's stamp of who speaks, the share a program is held to; init, soundd and displayd as the first to use it | a service stopped shows in `busmon`; a program that names another's prefix is refused |
| 5 | the readers moved over: the panel's meters, the task manager, System Settings, statsd | their `/proc` polling removed, CPU at idle measured before and after |

Each step is a kernel or a program that works by itself and passes the Go gate.

## 7. Decisions for Matt

1. **Who may subscribe: answered.** Anyone ("But anyone can listen").
2. **Programs that publish: answered.** Every program may, under its own name as the prefix (section 3).
3. **The names.** `/dev/system_bus`, `sysbus_*`, `lib/go/sysbus`, the callback as in section 4.
4. **Sizes.** 512 topics, 1,024 changes, values to 64 bytes.
5. **Where it sits in the order.** After the task manager's hand tests and before the icons, or after them.
