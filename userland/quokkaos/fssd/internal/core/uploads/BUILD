load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "uploads",
    srcs = [
        "errors.go",
        "finish.go",
        "interfaces.go",
        "models.go",
        "service.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/uploads",
    deps = [
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)

go_test(
    name = "uploads_test",
    srcs = [
        "service_test.go",
        "usage_test.go",
        "utils_test.go",
    ],
    embed = [":uploads"],
    deps = [
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/shares",
        "//userland/quokkaos/fssd/internal/core/shares/sharestest",
    ],
)
