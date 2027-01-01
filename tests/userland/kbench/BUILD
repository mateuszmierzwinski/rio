load("@rules_cc//cc:defs.bzl", "cc_binary")

# What the kernel's everyday services cost, one by one: a system call that
# does nothing, a page fault, a mapping made and dropped, a thread woken, a
# file opened. The same static binary runs on Linux (the yardstick) and on
# minikern, so each line is a ratio (the Firefox investigation, 2027-01-01:
# the same browser start costs the kernel 32 s here and 3.3 s there).
# musl-only.
cc_binary(
    name = "kbench",
    srcs = ["kbench.c"],
    copts = ["-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    target_compatible_with = ["//platforms:musl"],
)
