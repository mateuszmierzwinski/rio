load("@io_bazel_rules_go//go:def.bzl", "go_binary")

# The network side of the board stress run (test/hil/stress.py): TCP and UDP
# echo servers the host hammers, plus in-board loopback clients. Ordinary Go,
# `pure` and `static` like every program here: no loader, no libc.
go_binary(
    name = "echostress",
    srcs = ["main.go"],
    goarch = "riscv64",
    goos = "linux",
    pure = "on",
    static = "on",
    visibility = ["//kernel:__pkg__"],
)
