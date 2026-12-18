load("@io_bazel_rules_go//go:def.bzl", "go_library")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "stack",
    testonly = True,
    srcs = [
        "helpers.go",
        "stack.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/test/stack",
    deps = [
        "//userland/quokkaos/fssd/internal/compose",
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/drives",
        "//userland/quokkaos/fssd/internal/core/shares",
        "//userland/quokkaos/fssd/internal/core/supervisor",
        "//userland/quokkaos/fssd/web",
    ],
)
