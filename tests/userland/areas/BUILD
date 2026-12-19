load("@rules_cc//cc:defs.bzl", "cc_binary")

# K2.4 to K2.8: areas, on /dev/rio-test (minikern.testdev); it says so and passes where
# there is no such device. musl-only.
cc_binary(
    name = "areas_test",
    srcs = ["areas_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
