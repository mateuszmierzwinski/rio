load("@io_bazel_rules_go//go:def.bzl", "go_binary")

# Allocates and touches memory until the kernel refuses: the process must
# die and the machine must not. `pure` and `static` as `gotest`.
go_binary(
    name = "oomgo",
    srcs = ["main.go"],
    goarch = "riscv64",
    goos = "linux",
    pure = "on",
    static = "on",
    visibility = ["//kernel:__pkg__"],
)
