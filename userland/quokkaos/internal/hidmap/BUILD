load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# hidmap: a HID report map read far enough to find a mouse in it;
# pure. The Bluetooth service reads mice with it that offer no boot report
# (plan K10.5).
go_library(
    name = "hidmap",
    srcs = [
        "errors.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/hidmap",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "hidmap_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":hidmap"],
)
