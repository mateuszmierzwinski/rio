# adb and fastboot

Plan K10.4. One program, run under either name (`/usr/bin/fastboot` is a link to `/usr/bin/adb`), over the
kernel's `/dev/usbbulk` (see `cmd/mtp/README.md` for that path).

```sh
adb devices                  # the devices that show Android's debugger
adb shell getprop ro.product.model
fastboot devices             # the devices in their boot loader
fastboot getvar product      # one variable; "all" prints every line the boot loader sends
fastboot reboot              # also: continue
```

## The key

A phone lets a computer in by its RSA key. `adb` makes one the first time (`/root/.android/adbkey`, PKCS#8, mode
0600; `-key` names another) and sends its public half when the phone does not know it: the phone then asks its
owner, and `adb` waits up to two minutes for the answer. "Always allow from this computer" makes later
connections silent. The key is read from its file for each use and kept nowhere else.

## What is left out, on purpose

Nothing here writes to a device's storage: no `adb push`, `install` or `sideload`, no `fastboot flash`, `erase`,
`boot` or `oem`. Those can leave a phone that does not start; they are a decision for whoever owns the phone, and
a separate piece of work.

Also not there: `adb` over the network, `logcat` as a stream of its own (`adb shell logcat -d` works), port
forwarding, the `shell_v2` protocol (a command's exit status is not carried back), several commands at once.

**Not proved on a phone yet** (2026-12-31): the tests run against a simulated phone that checks the signature
with the key it was sent, as a device does.
