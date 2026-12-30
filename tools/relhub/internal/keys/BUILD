load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# Key and signature text forms, and the key id. Pure.
go_library(
    name = "keys",
    srcs = [
        "errors.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/keys",
    visibility = ["//tools/relhub:__subpackages__"],
)

go_test(
    name = "keys_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":keys"],
)
