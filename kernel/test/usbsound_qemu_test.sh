#!/usr/bin/env bash
# A USB sound device (plan K10.2) end to end in QEMU: a qemu-xhci with a
# usb-audio device whose sound goes to a WAV file, and
# tests/userland/usbsound's usbsound_test as /init playing two seconds of a
# 1 kHz tone through /dev/pcm1.
#
#   usbsound_qemu_test.sh <image> <usbsound_test> [prog_qemu_test.sh]
#
# What it proves: the audio class's descriptors read, the isochronous
# endpoint configured, the interface's setting and rate set, a packet each
# millisecond kept ahead of the controller from the ring, the periods
# counted at the right rate, and the tone itself in what the device was
# sent (its pitch, by counting where the recording crosses zero).
set -euo pipefail

image="$1"
program="$2"
here="$(cd "$(dirname "$0")" && pwd)"
prog_test="${3:-$here/prog_qemu_test.sh}"
tmp="${TEST_TMPDIR:-$(mktemp -d)}"

QEMU_EXTRA="-audiodev wav,id=snd,path=$tmp/heard.wav -device qemu-xhci,id=usbx -device usb-audio,bus=usbx.0,audiodev=snd" \
MINIKERN_EXTRA="minikern.usb ${MINIKERN_EXTRA:-}" \
    bash "$prog_test" "$image" "$program" 120

python3 -I - "$tmp/heard.wav" <<'PY'
import struct, sys, wave
w = wave.open(sys.argv[1], 'rb')
n, ch, rate = w.getnframes(), w.getnchannels(), w.getframerate()
s = struct.unpack('<%dh' % (n * ch), w.readframes(n))[::ch]
loud = [i for i, v in enumerate(s) if abs(v) > 2000]
if not loud:
    sys.exit('FAIL: the recording is silent (%d frames)' % n)
part = s[loud[0]:loud[-1] + 1]
crossings = sum(1 for a, b in zip(part, part[1:]) if a < 0 <= b)
hz = crossings * rate / len(part)
print('heard %.2f s of sound at about %.0f Hz' % (len(part) / rate, hz))
if not (1.5 < len(part) / rate < 2.6 and 950 < hz < 1050):
    sys.exit('FAIL: not two seconds of a 1 kHz tone')
print('PASS: the tone is in what the device was sent')
PY
