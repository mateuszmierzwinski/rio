#!/usr/bin/env python3
"""Power-cycles, stops U-Boot, and boots a named kernel image from the NVMe's boot partition with extra words."""
import os
import sys
import time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "kernel", "test", "hil"))
import board
image, extra = sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else ""
log = bytearray()
held = board.take_the_board(0.0)
with board.open_console() as port:
    board.power("POWER_DOWN"); time.sleep(10.0); board.power("POWER_UP")
    assert board.read_until(port, b"Hit any key to stop autoboot", 150, log), "no autoboot prompt"  # with USB disks attached the loader looks at them first: over a minute
    assert board.stop_autoboot(port, log), "no prompt"
    for c in ["nvme scan", f"fatload nvme 0:1 0x82000000 {image}",
              f'setenv bootargs "console=sbi minikern.disk=nvme minikern.init=1 {extra}"']:
        board.send(port, c)
        assert board.read_until(port, board.PROMPT, 30, log), c
    board.send(port, "booti 0x82000000 - ${fdtcontroladdr}")
    end = time.time() + 45
    while time.time() < end:
        log.extend(port.read(4096))
held.close()
t = bytes(log).decode("utf-8", "replace")
print(t[-600:])
