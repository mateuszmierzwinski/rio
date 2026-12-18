load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# strftime: a time printed by a strftime(3) format, GNU date's +FORMAT;
# shared by the shell's date builtin and coreutils' date.
go_library(
    name = "strftime",
    srcs = [
        "conversions.go",
        "interfaces.go",
        "models.go",
        "strftime.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/strftime",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "strftime_test",
    size = "small",
    srcs = [
        "strftime_test.go",
        "utils_test.go",
    ],
    embed = [":strftime"],
)
