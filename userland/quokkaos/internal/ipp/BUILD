load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# ipp: the Internet Printing Protocol's messages, written and read (RFC
# 8010); pure. The print service speaks it to printers and to programs
# (plan E5.7).
go_library(
    name = "ipp",
    srcs = [
        "errors.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/ipp",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "ipp_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":ipp"],
)
