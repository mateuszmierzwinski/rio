load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")
load("//testdata/fuzz:fuzz_corpus.bzl", "fuzz_corpus")

# The shell's lexer, parser and syntax tree. Runs nothing.
go_library(
    name = "syntax",
    srcs = [
        "ast.go",
        "compound.go",
        "errors.go",
        "heredoc.go",
        "interfaces.go",
        "lexer.go",
        "models.go",
        "params.go",
        "parser.go",
        "utils.go",
        "words.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

fuzz_corpus(
    name = "fuzz_corpus",
    package = "userland/quokkaos/internal/shell/syntax",
)

go_test(
    name = "syntax_test",
    srcs = ["syntax_test.go"],
    data = [":fuzz_corpus"],
    embed = [":syntax"],
)
