load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# /etc/rio/hub.conf: where the board's hub is and where rio-get keeps things.
go_library(
    name = "hubconf",
    srcs = [
        "errors.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/hubconf",
    visibility = ["//tools/relhub:__subpackages__"],
    deps = ["//tools/relhub/internal/manifest"],
)

go_test(
    name = "hubconf_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":hubconf"],
)
