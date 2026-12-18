load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# Runlevel membership on disk: the symlinks rc-update and rc edit.
go_library(
    name = "rclinks",
    srcs = ["rclinks.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rclinks",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["//userland/quokkaos/internal/runlevel"],
)

go_test(
    name = "rclinks_test",
    srcs = ["rclinks_test.go"],
    embed = [":rclinks"],
    deps = [
        "//userland/quokkaos/internal/adapters/osfs",
        "//userland/quokkaos/internal/runlevel",
    ],
)
