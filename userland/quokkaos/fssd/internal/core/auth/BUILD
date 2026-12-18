load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "auth",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth",
)

go_test(
    name = "auth_test",
    srcs = ["models_test.go"],
    embed = [":auth"],
)
