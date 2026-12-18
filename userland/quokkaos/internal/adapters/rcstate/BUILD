load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# Service states and stored values in a directory (/run/openrc).
go_library(
    name = "rcstate",
    srcs = [
        "paths.go",
        "rcstate.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rcstate",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/adapters/proc",
        "//userland/quokkaos/internal/adapters/shellos",
        "//userland/quokkaos/internal/openrc",
    ],
)

go_test(
    name = "rcstate_test",
    srcs = ["rcstate_test.go"],
    embed = [":rcstate"],
    deps = ["//userland/quokkaos/internal/openrc"],
)
