load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The board's state from the kernel's /proc and /sys: formats only, no HTTP.
go_library(
    name = "stats",
    srcs = [
        "area_collector.go",
        "collector.go",
        "errors.go",
        "interfaces.go",
        "models.go",
        "sysinfo.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/stats",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "stats_test",
    size = "small",
    srcs = [
        "stats_test.go",
        "sysinfo_test.go",
        "utils_test.go",
    ],
    embed = [":stats"],
)
