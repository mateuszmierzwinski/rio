load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# posixre: POSIX BRE and ERE compiled to Go's regexp (RE2), for grep and sed.
go_library(
    name = "posixre",
    srcs = ["posixre.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/posixre",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "posixre_test",
    size = "small",
    srcs = ["posixre_test.go"],
    embed = [":posixre"],
)
