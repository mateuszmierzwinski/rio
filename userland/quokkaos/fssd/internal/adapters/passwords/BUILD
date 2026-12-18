load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "passwords",
    srcs = [
        "bcrypt.go",
        "errors.go",
        "interfaces.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/passwords",
    deps = ["@org_golang_x_crypto//bcrypt"],
)

go_test(
    name = "passwords_test",
    srcs = ["bcrypt_test.go"],
    embed = [":passwords"],
)
