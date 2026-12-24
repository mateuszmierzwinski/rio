load("@rules_cc//cc:defs.bzl", "cc_binary")

# Descriptors passed over unix sockets (SCM_RIGHTS) and sendmsg/recvmsg with
# every buffer of their vectors, as Firefox's processes use them
# (docs/ui/firefox-port.md). The same static binary runs on Linux (the
# reference) and minikern. musl-only.
cc_binary(
    name = "unixfd_test",
    srcs = ["unixfd_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
