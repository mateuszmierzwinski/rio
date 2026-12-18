load("@io_bazel_rules_go//go:def.bzl", "go_binary")

# Exit while threads are being made (docs/STABILITY.md K15).
go_binary(
    name = "exitrace",
    srcs = ["main.go"],
    goarch = "riscv64",
    goos = "linux",
    pure = "on",
    static = "on",
    visibility = ["//kernel:__pkg__"],
)
