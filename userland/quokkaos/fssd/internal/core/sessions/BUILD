load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "sessions",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
        "store.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sessions",
)

go_test(
    name = "sessions_test",
    srcs = ["store_test.go"],
    embed = [":sessions"],
)
