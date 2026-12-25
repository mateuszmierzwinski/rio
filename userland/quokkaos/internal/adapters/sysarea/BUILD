load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The kernel's system-information area, mapped.
go_library(
    name = "sysarea",
    srcs = ["sysarea.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/sysarea",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["//userland/quokkaos/internal/stats"],
)

go_test(
    name = "sysarea_test",
    size = "small",
    srcs = ["sysarea_test.go"],
    embed = [":sysarea"],
    deps = ["//userland/quokkaos/internal/stats"],
)
