load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "fsys",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys",
)

go_test(
    name = "fsys_test",
    srcs = ["utils_test.go"],
    embed = [":fsys"],
)
