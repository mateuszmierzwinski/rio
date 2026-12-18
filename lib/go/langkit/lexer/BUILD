load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "lexer",
    srcs = [
        "languages.go",
        "lexer.go",
        "markdown.go",
        "scan.go",
    ],
    importpath = "mattmierzwinski.com/rio/lib/go/langkit/lexer",
    visibility = ["//visibility:public"],
)

go_test(
    name = "lexer_test",
    srcs = [
        "lexer_test.go",
        "markdown_test.go",
    ],
    embed = [":lexer"],
)
