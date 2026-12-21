load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "areafiles",
    srcs = ["areafiles.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/areafiles",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["//userland/quokkaos/internal/areas"],
)

go_test(
    name = "areafiles_test",
    srcs = ["areafiles_test.go"],
    embed = [":areafiles"],
)
