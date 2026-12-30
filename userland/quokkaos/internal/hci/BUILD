load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The Bluetooth host controller interface as packets (Core Specification,
# Vol 4 Part E): commands built, events read. Pure; cmd/bluetoothd owns the
# device.
go_library(
    name = "hci",
    srcs = [
        "errors.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/hci",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "hci_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":hci"],
)
