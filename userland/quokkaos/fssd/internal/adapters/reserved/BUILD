load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "reserved",
    srcs = [
        "errors.go",
        "reserved.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/reserved",
    deps = [
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/janitor",
    ],
)

go_test(
    name = "reserved_test",
    srcs = ["reserved_test.go"],
    embed = [":reserved"],
)
