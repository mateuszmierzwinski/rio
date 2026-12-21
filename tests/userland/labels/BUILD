load("@rules_cc//cc:defs.bzl", "cc_binary")

# A process's labels by the access it holds (E2.12): /proc/<pid>/labels.
# minikern only (Linux has no such file). musl-only.
cc_binary(
    name = "labels_test",
    srcs = ["labels_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
