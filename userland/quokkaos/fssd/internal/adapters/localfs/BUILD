load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "localfs",
    srcs = [
        "files.go",
        "localfs.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/localfs",
    deps = ["//userland/quokkaos/fssd/internal/core/fsys"],
)

go_test(
    name = "localfs_test",
    srcs = [
        "localfs_test.go",
        "utils_test.go",
    ],
    embed = [":localfs"],
    deps = ["//userland/quokkaos/fssd/internal/core/fsys"],
)
