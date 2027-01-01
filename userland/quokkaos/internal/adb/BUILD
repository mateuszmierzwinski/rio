load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# adb: Android's debugger protocol, far enough to connect and run a command
# (plan K10.4). The bytes travel through a Transport the caller gives.
go_library(
    name = "adb",
    srcs = [
        "client.go",
        "errors.go",
        "interfaces.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adb",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "adb_test",
    size = "small",
    srcs = ["client_test.go"],
    embed = [":adb"],
)
