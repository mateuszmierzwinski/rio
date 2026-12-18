load("@rules_cc//cc:defs.bzl", "cc_binary")

# B0.2/B2: musl threads end to end (clone, futex, TLS, join), static for
# minikern and Linux alike. musl-only, so a wildcard host build skips it.
cc_binary(
    name = "pthread_test",
    srcs = ["pthread_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
)
