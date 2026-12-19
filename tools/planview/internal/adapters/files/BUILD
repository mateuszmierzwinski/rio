load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "files",
    srcs = ["files.go"],
    importpath = "mattmierzwinski.com/rio/tools/planview/internal/adapters/files",
    visibility = ["//tools/planview:__subpackages__"],
    deps = ["//tools/planview/internal/review"],
)

go_test(
    name = "files_test",
    size = "small",
    srcs = ["files_test.go"],
    embed = [":files"],
    deps = ["//tools/planview/internal/review"],
)
