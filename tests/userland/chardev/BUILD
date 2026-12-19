load("@rules_cc//cc:defs.bzl", "cc_binary")

# C0.1: every operation of a character device, on /dev/rio-test (minikern.testdev); the same static
# binary says so and passes where there is no such device. musl-only.
cc_binary(
    name = "chardev_test",
    srcs = ["chardev_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
