load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The attribute protocol (Bluetooth Core Specification, Vol 3 Part F), the
# client's half: requests built, answers read with their lengths checked. Pure.
go_library(
    name = "att",
    srcs = [
        "errors.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/att",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "att_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":att"],
)
