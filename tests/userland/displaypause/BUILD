load("@rules_cc//cc:defs.bzl", "cc_binary")

# Programs on the display pause while the monitor is away (E2.13).
# minikern only (Linux has no such file). musl-only.
cc_binary(
    name = "displaypause_test",
    srcs = ["displaypause_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
