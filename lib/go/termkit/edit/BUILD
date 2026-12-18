load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "edit",
    srcs = [
        "buffer.go",
        "editor.go",
        "models.go",
    ],
    importpath = "mattmierzwinski.com/rio/lib/go/termkit/edit",
    visibility = ["//visibility:public"],
)

go_test(
    name = "edit_test",
    srcs = ["edit_test.go"],
    embed = [":edit"],
)
