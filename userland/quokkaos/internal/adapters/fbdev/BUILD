load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "fbdev",
    srcs = [
        "errors.go",
        "fbdev.go",
        "interfaces.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/fbdev",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["//userland/quokkaos/internal/rfb"],
)

go_test(
    name = "fbdev_test",
    srcs = ["fbdev_test.go"],
    embed = [":fbdev"],
)
