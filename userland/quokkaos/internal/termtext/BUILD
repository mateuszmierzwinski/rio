load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# termtext: how text is laid out on a character terminal (nanog, less).
go_library(
    name = "termtext",
    srcs = ["termtext.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/termtext",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "termtext_test",
    size = "small",
    srcs = ["termtext_test.go"],
    embed = [":termtext"],
)
