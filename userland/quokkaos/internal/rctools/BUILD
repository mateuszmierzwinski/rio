load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# What the OpenRC tools share.
go_library(
    name = "rctools",
    srcs = ["rctools.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/rctools",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/control",
        "//userland/quokkaos/internal/runlevel",
    ],
)

go_test(
    name = "rctools_test",
    srcs = ["rctools_test.go"],
    embed = [":rctools"],
    deps = [
        "//userland/quokkaos/internal/adapters/osfs",
        "//userland/quokkaos/internal/control",
    ],
)
