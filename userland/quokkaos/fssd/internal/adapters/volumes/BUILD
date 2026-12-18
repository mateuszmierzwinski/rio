load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "volumes",
    srcs = [
        "host.go",
        "minikern.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/volumes",
    deps = ["//userland/quokkaos/fssd/internal/core/drives"],
)

go_test(
    name = "volumes_test",
    srcs = [
        "adapters_test.go",
        "utils_test.go",
    ],
    embed = [":volumes"],
    deps = ["//userland/quokkaos/fssd/internal/core/drives"],
)
