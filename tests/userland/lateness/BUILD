load("@rules_cc//cc:defs.bzl", "cc_binary")

# Wakes every 10 ms and makes one system call, and says how late each was:
# what a display server or an input thread feels while something else keeps
# every processor busy (plan K4.2). `lateness [seconds] [rr-priority]`.
# musl-only.
cc_binary(
    name = "lateness",
    srcs = ["lateness.c"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    linkopts = ["-static"],
    target_compatible_with = ["//platforms:musl"],
)
