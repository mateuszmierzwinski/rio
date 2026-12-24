load("@rules_cc//cc:defs.bzl", "cc_binary")

# epoll_pwait and poll wait until what they watch is ready, the time is up or
# a signal comes: not until anything anywhere became ready, which a program
# with dozens of polling threads (Firefox) pays for in empty returns. The same
# static binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "pollwait_test",
    srcs = ["pollwait_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
