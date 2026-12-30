# bluetoothd

The beginning of RIO's own Bluetooth stack (plan K10.5; Matt, 2026-12-28: written from the Bluetooth specification,
not a port of BlueZ). The kernel only carries packets (`/dev/bluetooth`, `kernel/src/kernel/usbbt.c`); everything
above is here.

## What it does today

1. Resets the controller and asks who it is.
2. If it is a Realtek controller still in its ROM state, loads the maker's patch (`internal/rtlbt`). The board's
   dongle (2550:8761, an RTL8761B) reports revision `000b`, subversion `8761` before and `dfc6`/`d922` after.
3. Reads its address, says so in the log, and keeps the device until it is told to stop.

With `-listen 6s` it instead scans for low-energy advertisers and inquires for classic devices for that long, says
how many answered, and leaves: the check that the radio hears.

```
bluetoothd [-device /dev/bluetooth] [-firmware /lib/firmware] [-listen 6s]
```

It pairs with nothing yet: L2CAP, the security manager, GATT and HID come next.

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
- With the workstation beside the board made findable and advertising for a few seconds: 3 low-energy
  advertisements from 1 device and 1 classic device found in 10 s. With nothing advertising nearby: none, as the
  workstation's own adapter also heard none then.

## Tests

`bazel test //userland/quokkaos/cmd/bluetoothd/... //userland/quokkaos/internal/hci/... //userland/quokkaos/internal/rtlbt/...`
The controller is a fake on the other side of the `Transport` interface: one that needs no patch, a Realtek one that
takes it, one that stays in its ROM, one that refuses, one that never answers and one that never stops talking.
