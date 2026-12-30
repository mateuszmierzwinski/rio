load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The machine's clock, as the port the cores ask the time through.
go_library(
    name = "sysclock",
    srcs = [
        "interfaces.go",
        "sysclock.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/adapters/sysclock",
    visibility = ["//tools/relhub:__subpackages__"],
)

go_test(
    name = "sysclock_test",
    size = "small",
    srcs = ["sysclock_test.go"],
    embed = [":sysclock"],
)
