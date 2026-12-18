load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "files",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
        "service.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/files",
    deps = [
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)

go_test(
    name = "files_test",
    srcs = ["service_test.go"],
    embed = [":files"],
    deps = [
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/shares",
        "//userland/quokkaos/fssd/internal/core/shares/sharestest",
    ],
)
