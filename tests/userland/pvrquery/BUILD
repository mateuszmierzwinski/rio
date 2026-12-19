load("@rules_cc//cc:defs.bzl", "cc_binary")

# C6.4: every answer of DEV_QUERY as bytes, to compare with the Linux oracle's. musl-only.
cc_binary(
    name = "pvrquery",
    srcs = ["pvrquery.c"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    linkopts = ["-static"],
    target_compatible_with = ["//platforms:musl"],
)
