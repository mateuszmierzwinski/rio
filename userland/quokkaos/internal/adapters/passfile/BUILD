load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "passfile",
    srcs = ["passfile.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/passfile",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "passfile_test",
    srcs = ["passfile_test.go"],
    embed = [":passfile"],
)
