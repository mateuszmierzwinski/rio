load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# getopt: options anywhere, clusters split, -- ends them; on top of flag.
go_library(
    name = "getopt",
    srcs = ["getopt.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/getopt",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "getopt_test",
    size = "small",
    srcs = ["getopt_test.go"],
    embed = [":getopt"],
)
