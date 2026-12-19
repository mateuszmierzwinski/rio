load("@io_bazel_rules_go//go:def.bzl", "go_binary")

# K1.6: named Go threads to look at in the debugger.
go_binary(
    name = "gothreadnames",
    srcs = ["main.go"],
    goarch = "riscv64",
    goos = "linux",
    pure = "on",
    static = "on",
    visibility = ["//kernel:__pkg__"],
)
