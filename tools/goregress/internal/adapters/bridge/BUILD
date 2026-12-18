load("@io_bazel_rules_go//go:def.bzl", "go_library")

go_library(
    name = "bridge",
    srcs = [
        "bridge.go",
        "errors.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/goregress/internal/adapters/bridge",
    visibility = ["//tools/goregress:__subpackages__"],
    deps = ["//tools/goregress/internal/core/regress"],
)
