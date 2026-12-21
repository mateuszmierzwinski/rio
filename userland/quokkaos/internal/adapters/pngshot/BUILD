load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "pngshot",
    srcs = ["pngshot.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/pngshot",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "pngshot_test",
    srcs = ["pngshot_test.go"],
    embed = [":pngshot"],
)
