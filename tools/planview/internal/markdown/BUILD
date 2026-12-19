load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "markdown",
    srcs = ["markdown.go"],
    importpath = "mattmierzwinski.com/rio/tools/planview/internal/markdown",
    visibility = ["//tools/planview:__subpackages__"],
)

go_test(
    name = "markdown_test",
    size = "small",
    srcs = ["markdown_test.go"],
    embed = [":markdown"],
)
