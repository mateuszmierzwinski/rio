load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

go_library(
    name = "kdl_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/tools/kdl/cmd/kdl",
    visibility = ["//visibility:private"],
    deps = [
        "//tools/kdl/internal/adapters/uart",
        "//tools/kdl/internal/core/debugger",
    ],
)

go_binary(
    name = "kdl",
    embed = [":kdl_lib"],
    visibility = ["//visibility:public"],
)
