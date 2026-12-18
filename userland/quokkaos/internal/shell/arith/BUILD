load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The shell's arithmetic expansion, $((…)).
go_library(
    name = "arith",
    srcs = [
        "errors.go",
        "eval.go",
        "interfaces.go",
        "lexer.go",
        "models.go",
        "operators.go",
        "parser.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/shell/arith",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "arith_test",
    srcs = ["arith_test.go"],
    embed = [":arith"],
)
