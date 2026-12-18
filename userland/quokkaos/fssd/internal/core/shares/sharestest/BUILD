load("@io_bazel_rules_go//go:def.bzl", "go_library")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "sharestest",
    testonly = True,
    srcs = ["directory.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares/sharestest",
    deps = [
        "//userland/quokkaos/fssd/internal/adapters/localfs",
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)
