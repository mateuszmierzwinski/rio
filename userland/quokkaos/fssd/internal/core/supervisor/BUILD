load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "supervisor",
    srcs = [
        "interfaces.go",
        "models.go",
        "supervisor.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/supervisor",
    deps = [
        "//userland/quokkaos/fssd/internal/core/config",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)

go_test(
    name = "supervisor_test",
    srcs = ["supervisor_test.go"],
    embed = [":supervisor"],
    deps = [
        "//userland/quokkaos/fssd/internal/core/config",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)
