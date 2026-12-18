load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "protocols",
    srcs = [
        "errors.go",
        "interfaces.go",
        "service.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/protocols",
    deps = [
        "//userland/quokkaos/fssd/internal/core/config",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)

go_test(
    name = "protocols_test",
    srcs = ["protocols_test.go"],
    embed = [":protocols"],
    deps = [
        "//userland/quokkaos/fssd/internal/core/config",
        "//userland/quokkaos/fssd/internal/core/config/configtest",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)
