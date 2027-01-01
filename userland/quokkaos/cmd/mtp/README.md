# mtp: a phone's or a camera's files, read over USB

Plan K10.4. `mtp` speaks PTP and its extension MTP to a device plugged into the board: an Android phone set to
"File transfer", an iPhone (its pictures), a camera. It reads; it never writes to the device.

```sh
mtp                          # who the device is, and its storages
mtp ls                       # the top folder
mtp ls DCIM/Camera           # a folder (names are matched without regard to case)
mtp get DCIM/Camera/a.jpg    # one file, to its own name here
mtp get Music/x.mp3 /tmp/x   # or to a place named
mtp pictures /root/Phone     # everything under DCIM, into a folder; a second run copies only what is new
mtp -device 5 -storage 1 ls  # another device of /proc/usbbulk, its second storage (an SD card)
```

## How it is put together

| Part | What it is |
|---|---|
| `kernel/src/kernel/usbbulk.c` | `/dev/usbbulk`: control requests and transfers on one pair of bulk endpoints, each waited for. `/proc/usbbulk` lists what may be opened. |
| `internal/adapters/usbbulk` | the adapter to that node: one request a write, its answer the next read |
| `internal/ptp` | the protocol: containers, the device's, storage's and object's datasets, a session. Pure; it is given a transport. |
| `cmd/mtp` | the commands, and the files they write (`<name>.part` until whole) |

## What the phone has to be told

- **Android:** unlock it, and choose "File transfer" in the USB notification. Set to "Charging only" it shows no
  storage, and `mtp` says so.
- **iPhone:** unlock it and answer "Allow" when it asks whether this device may see its photos.

## Limits

- One transfer is 32 KiB (the kernel's), so a copy is two system calls for each 32 KiB.
- A file of 4 GiB or more says so with a size of 4,294,967,295; it is copied whole, and copied again by a second
  `pictures` run (its size cannot be compared).
- A phone that also shows a disk or a sound card on the same configuration is not given to programs (the kernel
  drives those), and is not listed.
- Names from the device are made safe before a file is made here: no `/`, no `..`, no control characters.
- **Not proved on a phone yet** (2026-12-31): every test is against a simulated device.
