load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The canonical release manifest: the bytes a publisher signs and a board
# verifies. Pure, and shared by the hub, relsign and rio-get, so there is one
# encoding and one grammar.
go_library(
    name = "manifest",
    srcs = [
        "errors.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/manifest",
    visibility = ["//tools/relhub:__subpackages__"],
)

go_test(
    name = "manifest_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":manifest"],
)
