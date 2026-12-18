load("@io_bazel_rules_go//go:def.bzl", "go_library")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "shares",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares",
    deps = [
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/fsys",
    ],
)
