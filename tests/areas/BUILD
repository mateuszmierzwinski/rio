load("@rules_cc//cc:defs.bzl", "cc_binary")

# X1.4: named shared areas on the board, from a member's side and an
# attacker's (run_on_board.sh). This target keeps it compiling.
cc_binary(
    name = "areatest",
    srcs = ["areatest.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
)
