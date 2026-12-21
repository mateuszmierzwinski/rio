load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "inputarea",
    srcs = ["inputarea.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/inputarea",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["//userland/quokkaos/internal/rfb"],
)

go_test(
    name = "inputarea_test",
    srcs = ["inputarea_test.go"],
    embed = [":inputarea"],
)
