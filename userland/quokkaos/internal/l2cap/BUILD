load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# L2CAP's basic frames (Bluetooth Core Specification, Vol 3 Part A): built,
# cut into the pieces a controller takes, and put together again from what
# another device sends, with every length bounded. Pure.
go_library(
    name = "l2cap",
    srcs = [
        "errors.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/l2cap",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "l2cap_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":l2cap"],
)
