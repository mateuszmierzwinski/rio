# rio-padd: the pad service

Game controllers for the desktop (plan K10.13). Only the Xbox layout is known.

| Part | Where | What it does |
|---|---|---|
| Kernel | `/dev/usbraw` (`kernel/src/core/usbraw.h`) | The transport. It configures a pad and listens to its reports the moment it is plugged in, and drops them while nobody holds the device. |
| Service | `rio-padd` (this directory) | Holds `/dev/usbraw`, asks a device it has not met for its configuration, gives an Xbox 360 pad a place and writes what it is doing into the pad area. |
| Area | `core.servers.input.pads` (`userland/ui/protocol/pads.h`) | Four places; the service writes, the desktop reads. |
| Desktop | `displayd/src/padwatch.c` | Hands the window in front an `EV_PAD` event when a pad changes, comes or goes, and tells a window that comes to the front every pad that is there. |
| Program | `pads_event_pad()` | Turns the event back into a pad: buttons, triggers, sticks. System Settings' Game Controllers view shows it. |

## Run

```
rio-padd        the service (started by /etc/init.d/padd)
rio-padd -v     the same, and every change printed
```

The service sleeps in a read; an idle pad sends about 500 reports a second and the service used 0.02 s of
processor time in two minutes of that on the board.

## Known on the board (2026-12-30)

- EasySMX X20 by cable (`045e:028e`): found after a replug, a reboot and a power cycle. It stops answering when
  left unconfigured for some seconds, which is why the kernel takes it at once and rests its hub port when it is
  found silent.

## Not built

- Pads over Bluetooth, the original Xbox pad, rumble and the ring of lights (no OUT endpoint in `/dev/usbraw` yet).
- Starting the service only when a pad appears: it starts with the system and sleeps.
- No game reads `EV_PAD` yet.
