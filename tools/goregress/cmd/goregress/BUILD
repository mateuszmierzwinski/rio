load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

go_library(
    name = "goregress_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/tools/goregress/cmd/goregress",
    visibility = ["//visibility:private"],
    deps = [
        "//tools/goregress/internal/adapters/bridge",
        "//tools/goregress/internal/adapters/httpprobe",
        "//tools/goregress/internal/adapters/sshboard",
        "//tools/goregress/internal/adapters/sysclock",
        "//tools/goregress/internal/core/regress",
    ],
)

# The suite runs on the host (the laptop or the workstation), against the board.
go_binary(
    name = "goregress",
    embed = [":goregress_lib"],
    visibility = ["//visibility:public"],
)
