load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# fastboot: Android's boot loader protocol, the asking part (plan K10.4).
# Pure: the bytes travel through a Transport the caller gives.
go_library(
    name = "fastboot",
    srcs = [
        "client.go",
        "errors.go",
        "interfaces.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/fastboot",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "fastboot_test",
    size = "small",
    srcs = ["client_test.go"],
    embed = [":fastboot"],
)
