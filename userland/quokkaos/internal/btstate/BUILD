load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# What the Bluetooth service knows and says: the devices heard (bounded),
# the status lines the desktop reads, the commands it writes back. Pure.
go_library(
    name = "btstate",
    srcs = [
        "errors.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/btstate",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["//userland/quokkaos/internal/hci"],
)

go_test(
    name = "btstate_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":btstate"],
    deps = ["//userland/quokkaos/internal/hci"],
)
