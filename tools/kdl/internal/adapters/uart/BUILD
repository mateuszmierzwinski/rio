load("@io_bazel_rules_go//go:def.bzl", "go_library")

go_library(
    name = "uart",
    srcs = ["uart.go"],
    importpath = "mattmierzwinski.com/rio/tools/kdl/internal/adapters/uart",
    visibility = ["//tools/kdl:__subpackages__"],
    deps = ["//tools/kdl/internal/core/debugger"],
)
