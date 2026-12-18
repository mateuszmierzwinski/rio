load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The shell's pattern matching notation: case, ${x#p} and pathname expansion.
go_library(
    name = "pattern",
    srcs = [
        "interfaces.go",
        "pattern.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/shell/pattern",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "pattern_test",
    srcs = ["pattern_test.go"],
    embed = [":pattern"],
)
