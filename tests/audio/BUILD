load("@rules_cc//cc:defs.bzl", "cc_binary")

# E3.1: a WAV file or a tone through /dev/pcm0, the board's jack. Built for
# the board with the B1 musl toolchain; this target keeps it compiling.
cc_binary(
    name = "pcmplay",
    srcs = ["pcmplay.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
    linkopts = ["-lm"],
)

# E3.1: /dev/pcm0 against a hostile holder, on the board.
cc_binary(
    name = "pcmhostile",
    srcs = ["pcmhostile.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
)
