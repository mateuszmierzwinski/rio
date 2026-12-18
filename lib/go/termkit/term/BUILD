load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "term",
    srcs = [
        "input.go",
        "models.go",
        "screen.go",
    ],
    importpath = "mattmierzwinski.com/rio/lib/go/termkit/term",
    visibility = ["//visibility:public"],
)

go_test(
    name = "term_test",
    srcs = ["term_test.go"],
    embed = [":term"],
)
