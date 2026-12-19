load("@rules_cc//cc:defs.bzl", "cc_binary")

# K1.6: named threads to look at in the debugger (kernel/test/kdl_tool_qemu_test.sh).
cc_binary(
    name = "threadnames",
    srcs = ["threadnames.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
)
