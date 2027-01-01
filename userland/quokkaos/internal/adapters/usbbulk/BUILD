load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# usbbulk: the adapter to the kernel's /dev/usbbulk, a device's bulk
# endpoints in a program's hands (plan K10.4).
go_library(
    name = "usbbulk",
    srcs = [
        "errors.go",
        "interfaces.go",
        "link.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/usbbulk",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "usbbulk_test",
    size = "small",
    srcs = ["link_test.go"],
    embed = [":usbbulk"],
)
