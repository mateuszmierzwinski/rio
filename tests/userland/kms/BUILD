load("@rules_cc//cc:defs.bzl", "cc_binary")

# The display card's interface (E2.7): the same binary on Linux with vkms and on minikern.
# musl-only, static.
cc_binary(
    name = "kms_test",
    srcs = ["kms_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
