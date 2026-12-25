load("@rules_cc//cc:defs.bzl", "cc_binary")

# What a path names is asked again after every way a name can change: the
# kernel remembers what paths' prefixes name (xfsmount.c, "names kept in
# memory"), and a name remembered past its change is the wrong file opened.
# The same static binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "names_test",
    srcs = ["names_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    linkopts = ["-static"],
    target_compatible_with = ["//platforms:musl"],
    deps = ["//tests/userland/check"],
)
