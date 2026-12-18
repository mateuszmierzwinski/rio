load("@io_bazel_rules_go//go:def.bzl", "go_library")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "configtest",
    testonly = True,
    srcs = ["memory.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config/configtest",
    deps = ["//userland/quokkaos/fssd/internal/core/config"],
)
