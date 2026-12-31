# bluetoothd

The beginning of RIO's own Bluetooth stack (plan K10.5; Matt, 2026-12-28: written from the Bluetooth specification,
not a port of BlueZ). The kernel only carries packets (`/dev/bluetooth`, `kernel/src/kernel/usbbt.c`); everything
above is here.

## What it does today

1. Resets the controller and asks who it is.
2. If it is a Realtek controller still in its ROM state, loads the maker's patch (`internal/rtlbt`). The board's
   dongle (2550:8761, an RTL8761B) reports revision `000b`, subversion `8761` before and `dfc6`/`d922` after.
3. Tells it which events to send (after a reset a controller sends no low-energy event at all), reads its address,
   says so in the log, and keeps the device until it is told to stop.

Two checks can be asked for instead of keeping the device:

- `-listen 6s`: scan for low-energy advertisers and inquire for classic devices that long, and say how many answered.
- `-services aa:bb:cc:dd:ee:ff` (`-random` for a random address): connect to that low-energy device, list its
  primary services and what it calls itself, and end the connection. This is the whole path a mouse will use:
  a connection, L2CAP frames cut to the controller's 27-byte packets and put together again (`internal/l2cap`),
  and attribute requests and their answers (`internal/att`). What the other device asks of us meanwhile is
  answered ("not supported": this side serves nothing yet), because an unanswered request ends the connection
  after thirty seconds.

```
bluetoothd [-device /dev/bluetooth] [-firmware /lib/firmware] [-listen 6s | -services <address> [-random]]
```

It pairs with nothing yet: the security manager, notifications and HID over GATT come next, then classic.

**The device is opened so that a read with nothing waiting answers at once.** A read that waits in the kernel
outlasts every deadline here whenever the controller has nothing to say; two runs hung that way before it was found
(the Go runtime's own stack dump showed the read).

## What the desktop asks

While it serves, the service writes its status to `/run/bluetoothd.status` and takes commands as files in
`/run/bluetoothd.cmd.d`, one line each: `enable`, `disable`, `connect <address>` and `search`. The panel's
Bluetooth sheet and System Settings' Bluetooth view both read the one and write the other
(`userland/ui/protocol/btstatus.h`).

**Switching Bluetooth on searches for devices, and so does `search`** (Matt, 2026-12-31): the list begins again,
the scan is started anew, and for ten seconds the status carries `searching 1`. The search hears low-energy
devices; classic ones are not listed, since nothing here can use one yet.

## The firmware

Realtek's files are not in this repository and never will be. On the build machine they are fetched into
`firmware/rtl_bt/` (gitignored); on the board they live in `/lib/firmware/rtl_bt/`:

```
for f in rtl8761bu_fw.bin rtl8761bu_config.bin; do
  curl -sSL -o firmware/rtl_bt/$f https://gitlab.com/kernel-firmware/linux-firmware/-/raw/main/rtl_bt/$f
done
```

Their licence is linux-firmware's `LICENCE.rtlwifi_firmware.txt` (redistributable, unmodified). How the patch is
loaded was learned from Linux's `drivers/bluetooth/btrtl.c`, read for facts only (Matt, 2026-12-30); no code of it
is here. The facts are listed at the top of `internal/rtlbt/models.go`.

## Measured on the board (2026-12-30)

- Patch of 30,210 bytes loaded in 120 pieces in under a second.
- With the workstation beside the board made findable and advertising for a few seconds: its advertisements heard
  and the inquiry finds it. With nothing advertising nearby: none, as the workstation's own adapter also heard none.
- Connected to the workstation while it advertised (asked every 45 ms), its four primary services listed in under a
  second (1800 Generic Access, 1801 Generic Attribute, 180a Device Information and BlueZ's MIDI service), its name
  read, the connection ended cleanly: 7 data packets out, 8 in, none lost.

## Tests

`bazel test //userland/quokkaos/cmd/bluetoothd/... //userland/quokkaos/internal/{hci,rtlbt,l2cap,att}/...`
The controller is a fake on the other side of the `Transport` interface: one that needs no patch, a Realtek one that
takes it, one that stays in its ROM, one that refuses, one that never answers and one that never stops talking. Behind
it, for connections, a fake device: one that lists its services over several answers and asks things of its own, one
that is not there, one whose list never ends, one that answers behind the search, and one that goes away mid-request.
