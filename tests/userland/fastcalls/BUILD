load("@rules_cc//cc:defs.bzl", "cc_binary")

# The calls the kernel answers without its lock (clock_gettime, the caller's
# own ids; kernel/fastcall.h) answer as the others do: the same values, the
# same refusals for a bad address, and no harm when another thread unmaps
# the memory the answer goes to. The same static binary runs on Linux (the
# reference) and minikern. musl-only.
cc_binary(
    name = "fastcalls_test",
    srcs = ["fastcalls_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
