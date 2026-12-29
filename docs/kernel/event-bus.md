# The system's events as a bus: a design

Status: **a proposal, waiting for Matt**. Plan row K9.1. Nothing of it is built. Asked for by Matt in the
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

**The kernel**, for what it knows itself: volumes and mounts, sensors, USB devices, network interfaces and
the DHCP client (both are in the kernel here), the display (HDMI plugged, the mode), memory and load.
`sysbus_set_u64("/hw/sensors/soc/temp", 51300)` and its siblings; a value equal to the one there is not a
change and wakes nobody.

**A few named programs**, for what only they know: init for services started and stopped, soundd for the
volume and the filters, displayd for the desktop's own state. They write a line to `/dev/system_bus`, each
under its own prefix (`/svc/`, `/audio/`, `/desktop/`), and the kernel checks who is writing against a policy
file, as it does for areas (by path and measured hash, `/etc/rio/areas.d`). Nobody else can write; a program
cannot say a thing under another's prefix.

A publisher may be in an interrupt (a USB plug, HDMI's hot-plug line). Publishing takes one short lock of the
bus's own and never the kernel lock; the wake of the sleepers is left for the hart's way out of the
interrupt, where the scheduler may be entered.

### 3.1 The first topics

| Prefix | Topics | Changes when |
|---|---|---|
| `/hw/sensors/<name>/` | `temp`, `lowest`, `highest`, `label` | the reading moves by half a degree, or 10 s passed |
| `/hw/usb/<port>/` | `present`, `vendor`, `product`, `class`, `name` | a device is plugged or pulled |
| `/hw/display/hdmi/` | `connected`, `width`, `height`, `refresh` | the cable, the mode |
| `/mount/volumes/<volume>/` | `size`, `free`, `filesystem`, `mountpoint`, `label` | mounted, unmounted; `free` when it moves by 1 MiB |
| `/net/<interface>/` | `up`, `carrier`, `speed`, `mac`, `ipv4`, `prefix`, `gateway`, `dns`, `dhcp` | link, lease, a setting by hand |
| `/sys/` | `load1`, `memory/available`, `memory/cached`, `processes`, `threads` | once a second while somebody is subscribed |
| `/svc/<service>/` | `state` (started, stopped, failed), `pid` | init starts or stops it |
| `/audio/` | `volume`, `muted`, `filters/<name>` | soundd |

"Everything Kernel knows about" is then a matter of adding a line where the kernel learns a thing. The list
above is the first cut, not the limit.

## 4. The libraries

One for C (`lib/c/sysbus`, linked statically like everything in the userland) and one for Go
(`lib/go/sysbus`, raw system calls for `mmap` and `futex`, no cgo), with the same four ideas:

| | C | Go |
|---|---|---|
| open | `sysbus_open(&bus)` | `sysbus.Open()` |
| subscribe | `sysbus_subscribe(&bus, "/hw/sensors/#", on_update, ctx)` | `bus.Subscribe("/hw/sensors/#", onUpdate)` |
| the function | `void on_update(const char *path, uint8_t type, const struct sysbus_value *value, void *ctx)` | `func(path string, valueType uint8, value any)` |
| wait and deliver | `sysbus_wait(&bus, timeout_ms)` in the program's own loop | `bus.Run(ctx)` in a goroutine, or `bus.Wait(timeout)` |

Filters are MQTT's: `+` for one level, `#` for the rest. On subscribing, the function is called once for
every matching topic that has a value now, so a program needs no second way to learn the state it starts in.
In Go, `value` is `bool`, `int64`, `uint64`, `string` or `[]byte` by `valueType`.

`sysbus_wait` is made to sit in an existing loop: libui programs already wait with a timeout, so a window
program calls it with 0 in its loop, or gives the bus's word to the same futex wait. A tool, `busmon`, prints
the stream (`busmon '/net/#'`), as `mosquitto_sub` does: it is also the test that the two libraries agree.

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
| 4 | the write side with its policy: init, soundd, displayd | a service stopped shows in `busmon` |
| 5 | the readers moved over: the panel's meters, the task manager, System Settings, statsd | their `/proc` polling removed, CPU at idle measured before and after |

Each step is a kernel or a program that works by itself and passes the Go gate.

## 7. Decisions for Matt

1. **Who may subscribe.** "Read only for system level services" can mean that only named programs may map
   the bus, or that the bus is read-only and anybody may read it. `/dev/system_info` is the second (anyone
   may map it). I recommend the second for the kernel's topics, with a mark on a topic that only policy
   members see (nothing in the first cut needs it).
2. **Programs that publish.** Section 3 lets init, soundd and displayd write under their own prefixes. The
   other reading of "from kernel" is that only the kernel publishes, and services are seen only as far as
   the kernel sees them (a process started, a process ended). I recommend letting the three write: "audio
   filters changes" and "services started/stopped" are not things the kernel knows.
3. **The names.** `/dev/system_bus`, `sysbus_*`, `lib/go/sysbus`, the callback as in section 4.
4. **Sizes.** 512 topics, 1,024 changes, values to 64 bytes.
5. **Where it sits in the order.** After the task manager's hand tests and before the icons, or after them.
