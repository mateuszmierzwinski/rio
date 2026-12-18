load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "authn",
    srcs = [
        "authenticator.go",
        "cache.go",
        "errors.go",
        "interfaces.go",
        "lockout.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/authn",
    deps = ["//userland/quokkaos/fssd/internal/core/auth"],
)

go_test(
    name = "authn_test",
    srcs = ["authenticator_test.go"],
    embed = [":authn"],
    deps = ["//userland/quokkaos/fssd/internal/core/auth"],
)
