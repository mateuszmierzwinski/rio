load("@io_bazel_rules_go//go:def.bzl", "go_binary")

# Many failed execs, then a check that the parent's memory is still its own:
# the regression test for wait4 destroying a vfork child's shared table.
go_binary(
    name = "vforkfail",
    srcs = ["main.go"],
    goarch = "riscv64",
    goos = "linux",
    pure = "on",
    static = "on",
    visibility = ["//kernel:__pkg__"],
)
