load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# A paired Bluetooth device's keys as kept text: written, and read back as
# any file is. Pure.
go_library(
    name = "btbond",
    srcs = [
        "errors.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/btbond",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["//userland/quokkaos/internal/smp"],
)

go_test(
    name = "btbond_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":btbond"],
    deps = ["//userland/quokkaos/internal/smp"],
)
