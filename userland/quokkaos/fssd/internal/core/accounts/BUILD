load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "accounts",
    srcs = [
        "changes.go",
        "errors.go",
        "interfaces.go",
        "models.go",
        "service.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/accounts",
    deps = ["//userland/quokkaos/fssd/internal/core/config"],
)

go_test(
    name = "accounts_test",
    srcs = [
        "service_test.go",
        "utils_test.go",
    ],
    embed = [":accounts"],
    deps = [
        "//lib/go/sealed",
        "//userland/quokkaos/fssd/internal/core/config",
        "//userland/quokkaos/fssd/internal/core/config/configtest",
    ],
)
