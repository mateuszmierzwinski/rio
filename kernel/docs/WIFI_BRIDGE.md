# Debugging the board over Wi-Fi: the Purple TestBed Bridge

Since 2026-12-16 the VisionFive 2 does not need a USB cable to this machine. An
ESP32 bridge (the **Purple TestBed Bridge**, `src/c/iot/ethbridge`; a WT32-ETH01)
sits next to the board and gives three things over the house Wi-Fi:

| What | How | Where |
|---|---|---|
| **Internet pass-through** | the board's Ethernet, bridged onto Wi-Fi as the board's own MAC | the board keeps its address, **192.168.86.20** |
| **The board's UART console**, both ways | raw TCP, 115200 8N1, last 8 KB replayed on connect | **192.168.86.29:2323** |
| **GPIO**, including the **power rail** | a line protocol (`SET`/`GET`/`TAG`/`LIST`/`STATS`) | **192.168.86.29:4242** |

192.168.86.29 is the bridge's own address, a DHCP lease under the hostname
`purple-testbed-bridge-4158`. If it moves, the router's lease list has it by that
name. The bridge's own manual (setup, protocol, limits) is
`src/c/iot/ethbridge/README.md`.

```bash
BRIDGE=192.168.86.29
```

## Quick reference (all three proven 2026-12-16, board in another room)

```bash
ssh root@192.168.86.20                                       # the board, through the bridge
socat -,raw,echo=0,escape=0x1d TCP:$BRIDGE:2323              # its console (Ctrl-] quits)
printf 'SET RAIL HIGH\n' | timeout 2 nc $BRIDGE 4242         # power OFF
printf 'SET RAIL LOW\n'  | timeout 2 nc $BRIDGE 4242         # power ON
printf 'STATS\n'         | timeout 2 nc $BRIDGE 4242         # link + frame counters
```

A power-cycle (HIGH, 4 s, LOW) brings the board back on .20 in ~25 s, answering pings in
a few milliseconds from the start.
- **If one machine sees replies 0.5–1.6 s late for the first minute** and the router does
  not, that machine is on the LAN twice (e.g. Wi-Fi and Ethernet) and answers ARP on both
  (STABILITY.md K2). Set `net.ipv4.conf.all.arp_ignore = 1` and `arp_announce = 2` there.
- The bridge's `TRACE` (control port) splits any ping into the board's turnaround, the
  bridge's own time, and the air. The rail's level and the `RAIL`
tag live in the bridge's flash, so the board's power survives a bridge restart.

## Wiring

| VisionFive 2 | Bridge (WT32-ETH01) | Notes |
|---|---|---|
| RJ45 of GMAC1 (`/soc/ethernet@16040000`, the port minikern drives) | RJ45 | links at **100 Mbit**: the bridge's PHY is 10/100 |
| 40-pin header pin 8, UART TX | **RXD** (GPIO5) | crossed; 3.3 V only |
| 40-pin header pin 10, UART RX | **TXD** (GPIO17) | |
| 40-pin header pin 6, GND | GND | |
| power brick, through a Digital Loggers IoT Relay (**normally ON** outlet) | **GPIO4** to the relay's control input `+`, GND to `−` | see [Power](#power); GPIO34–39 are input-only and cannot drive it |

Not TX0/RX0 on the bridge: those are the ESP32's own console and its flashing port.

## Internet pass-through

The bridge clones the board's MAC (`6c:cf:39:00:b6:89`) onto its Wi-Fi station and
forwards every frame from that MAC, so the router sees the board exactly as on a
cable: the same DHCP lease (.20), IPv6 link-local `fe80::6ecf:39ff:fe00:b689`, SSH,
SFTP. Measured 2026-12-16: 0 of 40 pings lost, full 1514-byte frames both ways,
SFTP of the 786,945-byte kernel intact at ~400 KB/s (the ESP32's Wi-Fi is the limit,
not the cable).

- **A kernel older than 2026-12-16 does not work behind the bridge.** At 100 Mbit the
  board's YT8531 PHY must invert its transmit clock (`motorcomm,tx-clk-100-inverted`
  in the tree); before `phy_apply_link_timing()` in `src/drivers/dwmac.c` the link came
  up and lost ~95 % of frames, and DHCP got nothing. The boot log says which polarity
  it chose: `dwmac: transmit clock inverted at 100 Mbit, as the tree asks`.
- **minikern sets the link up once, at boot.** Moving the cable between the bridge
  and a switch needs a reboot; the running kernel keeps the old speed and goes deaf.
- **With the board on a cable to the switch, the clone is a conflict.** The bridge still
  announces the board's factory MAC on the air every 60 s (and its own .29 under it), so
  the network sends the board's frames to the bridge until the board next transmits:
  blackouts of 5 to 20 s about once a minute (measured 2026-12-28). Until the bridge has a
  mode without the clone, the board runs with `minikern.mac=6e:cf:39:00:b6:89` (its own
  address with the locally-administered bit) and a fixed `minikern.ip=192.168.86.20/24`
  in `/boot/cmdline.txt`.
- Only the board's MAC is bridged: no switch with several devices behind it, and the
  board cannot reach the bridge's own address (.29).
- When something is lost, `STATS` on the control port says on which side: see
  [Diagnosing the link](#diagnosing-the-link).

## The console

```bash
socat -,raw,echo=0,escape=0x1d TCP:$BRIDGE:2323     # interactive; Ctrl-] quits
timeout 5 nc $BRIDGE 2323 > board.log               # the last 8 KB, without waiting
nc $BRIDGE 2323 | tee board.log                     # follow it
nc --recv-only $BRIDGE 2323 > board.log &          # in the background: without --recv-only, nc
                                                    # quits at stdin's EOF right after the replay
```

- **Connecting replays the last 8 KB first**, so a boot or a panic printed while
  nobody was connected is still there. A boot prints more than 8 KB: to keep a whole
  boot, connect *before* power-cycling (see the recipes).
- Up to 3 clients at once; each sees all output, and what any of them types reaches
  the board. A client too slow to keep up loses bytes; the others don't.
- Typing works for **U-Boot** (interrupting autoboot, booting by hand) and for
  anything the kernel runs on the console. **QuokkaOS starts no shell on the
  console** (its `TASK.md`): after `init: runlevel default is up`, typed bytes are only
  echoed by the tty. A rescue therefore goes through U-Boot or SSH.
- This replaces `/dev/ttyUSB0`. `test/hil/board.py` still opens a local serial port
  and a local GPIO relay, so **the harness does not run over the bridge yet** (open
  item): use the recipes below by hand until it does.

## Power

A Digital Loggers IoT Relay switches the board's power brick, driven by bridge
**GPIO4** (the pin that stays still while the ESP32 itself boots, so a bridge restart
does not glitch the rail). **Wired and proven 2026-12-16**: `SET RAIL HIGH` dropped the board off the network within ~2 s, `LOW` brought it back, and a console connected beforehand captured the whole boot from `U-Boot SPL` onwards (22 KB). The pin is tagged `RAIL` on the bridge.

Plug the brick into the relay's **normally ON** outlet. Then the board stays powered
whenever the control line is low, floating, or the bridge is off or rebooting; only
a deliberate `HIGH` cuts it. A 10 kΩ resistor from GPIO4 to GND keeps the line low
in the few hundred milliseconds before the bridge restores its saved pin states.

Once, to give the pin a name (the name and the level are kept in the bridge's flash):

```bash
printf 'TAG 4 RAIL\n' | timeout 2 nc $BRIDGE 4242     # -> OK 4 RAIL
```

Then, with the normally-ON outlet, **HIGH is off and LOW is on**:

```bash
printf 'SET RAIL HIGH\n' | timeout 2 nc $BRIDGE 4242  # power off
printf 'SET RAIL LOW\n'  | timeout 2 nc $BRIDGE 4242  # power on
printf 'GET RAIL\n'      | timeout 2 nc $BRIDGE 4242  # -> OK 4 RAIL LOW
```

`nc` needs the `timeout`: the control port keeps a connection open for further
commands, so `nc` would wait for ever after the reply.

## Recipes

### Power-cycle the board and keep the whole boot log

```bash
nc $BRIDGE 2323 > boot.log &                     # connect first: nothing is lost
printf 'SET RAIL HIGH\n' | timeout 2 nc $BRIDGE 4242; sleep 3
printf 'SET RAIL LOW\n'  | timeout 2 nc $BRIDGE 4242
sleep 40; kill %1
grep -a -E 'dwmac|net:|KLOCK|panic' boot.log
```

The board takes ~8 s from power to `DRAM: 8 GiB`, then U-Boot's boot menu (entries `minikern from SD`, `nvme 0`, `Exit`; a **2-second** countdown), then minikern; the network is up ~12–14 s after the kernel starts.

### Install a kernel and boot it

```bash
bazel build //kernel:minikern_board    # this PC or the laptop
K=$(readlink -f bazel-out/k8-fastbuild/bin/kernel/minikern_board.elf)
sftp root@192.168.86.20 <<EOF
rename /boot/minikern.bin /boot/minikern.bin.prev-$(date +%Y%m%d)x
put $K /boot/minikern.bin
EOF
```

`x` stands for a letter **not already used on the board** (`ls /boot`): two sessions
picking the same `.prev-` name overwrote a backup on 2026-12-16. Then power-cycle as
above, or `ssh root@192.168.86.20 reboot`, and read the console. Never
`rc restart sshd` over SSH: it leaves sshd stopped (QuokkaOS `TASK.md`).

### Stop U-Boot and boot something else

U-Boot's countdown is a boot menu, and Enter picks the default entry. **ESC** leaves
it for the `StarFive #` prompt, as `test/hil/board.py` does. ESC can land while the
menu is still drawing, so it is sent three times. Scripted through the console:

```bash
exec 3<>/dev/tcp/$BRIDGE/2323; cat <&3 > uboot.log &
printf 'SET RAIL HIGH\n' | timeout 2 nc $BRIDGE 4242; sleep 3
printf 'SET RAIL LOW\n'  | timeout 2 nc $BRIDGE 4242
sleep 9; for i in 1 2 3; do printf '\033' >&3; sleep 1; done
printf 'nvme scan\r' >&3; sleep 1
printf 'fatload nvme 0:1 0x82000000 minikern.bin.prev-20261215n\r' >&3; sleep 2
printf 'setenv bootargs "console=sbi minikern.init=1"\r' >&3
printf 'booti 0x82000000 - ${fdtcontroladdr}\r' >&3
```

This boots a backup kernel once without changing anything saved (no `saveenv`):
the recovery path when a new kernel hangs before the network comes up. The prompt's
commands are in `docs/BOOTING.md`. In practice: open the console interactively with
`socat`, press ESC during the menu, and type at the prompt.

### Diagnosing the link

```bash
printf 'STATS\n' | timeout 2 nc $BRIDGE 4242
```

```
link 100 Mbit full duplex     <- the bridge's view of the cable
wifi up
wire_rx 40                    <- frames the board sent (from its MAC)
wire_dropped 0                <- the board's frames the bridge could not queue
air_tx_ok 40 / air_tx_fail 0  <- of those, sent on Wi-Fi
air_rx 2516                   <- frames from Wi-Fi
eth_tx_ok 42 / eth_tx_fail 0  <- of those, put on the cable for the board
```

The counters run from the bridge's last restart. Read them before and after a test
(`ping -c40 192.168.86.20`). Frames put on the cable (`eth_tx_ok` rising) with
`wire_rx` flat mean the board is not answering or not receiving, which is how the
100 Mbit PHY bug was found. `eth_tx_fail` rising means no link. The board's own
side is in its boot log: `net: rx N tx M; dropped: …`.
