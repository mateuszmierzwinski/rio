load("@rules_cc//cc:defs.bzl", "cc_binary")

# A process that ends, or runs a new program, while a vfork child of
# another of its threads still runs on its page tables. Before 2026-12-26
# the tables were freed under the child, whose next fault walked freed
# memory with the kernel lock held: the board hung (`KLOCK STUCK`). There is
# no graceful failure: on a kernel with the defect this test hangs the
# machine. musl-only.
cc_binary(
    name = "vforkexit",
    srcs = ["vforkexit.c"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    linkopts = ["-static"],
    target_compatible_with = ["//platforms:musl"],
)
