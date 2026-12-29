load("@rules_cc//cc:defs.bzl", "cc_binary")

# K10.2: a tone through a USB sound device (/dev/pcm1), run as /init in QEMU
# with a usb-audio device that records what it is sent
# (kernel/test/usbsound_qemu_test.sh looks for the tone). musl-only.
cc_binary(
    name = "usbsound_test",
    srcs = ["usbsound_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static", "-lm"],
    deps = ["//tests/userland/check"],
)
