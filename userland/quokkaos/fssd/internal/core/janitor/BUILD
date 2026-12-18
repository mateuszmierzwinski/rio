load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "janitor",
    srcs = [
        "interfaces.go",
        "janitor.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/janitor",
)

go_test(
    name = "janitor_test",
    srcs = ["janitor_test.go"],
    embed = [":janitor"],
)
