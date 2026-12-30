load("@rules_cc//cc:defs.bzl", "cc_binary")

# The Bluetooth controller asked who it is and what it hears, through
# /dev/bluetooth alone (plan K10.5). For the board.
cc_binary(
    name = "hciprobe",
    srcs = ["hciprobe.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
)
