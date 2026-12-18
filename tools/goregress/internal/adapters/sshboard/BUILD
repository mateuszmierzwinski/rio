load("@io_bazel_rules_go//go:def.bzl", "go_library")

go_library(
    name = "sshboard",
    srcs = [
        "errors.go",
        "sshboard.go",
        "terminal.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/goregress/internal/adapters/sshboard",
    visibility = ["//tools/goregress:__subpackages__"],
    deps = [
        "//tools/goregress/internal/core/regress",
        "@org_golang_x_crypto//ssh",
        "@org_golang_x_crypto//ssh/knownhosts",
    ],
)
