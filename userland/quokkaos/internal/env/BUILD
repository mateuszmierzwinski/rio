load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The environment a service runs with. Pure: it never reads init's own
# environment, which is what makes a boot reproducible.
go_library(
    name = "env",
    srcs = [
        "env.go",
        "errors.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/env",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "env_test",
    srcs = ["env_test.go"],
    embed = [":env"],
)
