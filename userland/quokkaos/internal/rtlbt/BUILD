load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# A Realtek Bluetooth controller's patch: the maker's file read, the patch for
# this ROM chosen and cut into the pieces its download command takes. Pure;
# the firmware is fetched to the board, never part of the repository.
go_library(
    name = "rtlbt",
    srcs = [
        "errors.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/rtlbt",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["//userland/quokkaos/internal/hci"],
)

go_test(
    name = "rtlbt_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":rtlbt"],
    deps = ["//userland/quokkaos/internal/hci"],
)
