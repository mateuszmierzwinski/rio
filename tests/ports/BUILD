load("@rules_cc//cc:defs.bzl", "cc_binary")

# X1.3: message ports carrying handles on the board, from a program's side and
# an attacker's (run_on_board.sh). This target keeps it compiling.
cc_binary(
    name = "porttest",
    srcs = ["porttest.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
)
