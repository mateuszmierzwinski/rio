load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "keyfile",
    srcs = [
        "errors.go",
        "keyfile.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/keyfile",
    deps = ["//lib/go/sealed"],
)

go_test(
    name = "keyfile_test",
    srcs = ["keyfile_test.go"],
    embed = [":keyfile"],
)
