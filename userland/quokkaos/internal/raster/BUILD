load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# raster: PWG Raster and URF pages written, and a picture fitted on a page;
# pure. The print service sends them to printers that take no document
# (plan E5.7).
go_library(
    name = "raster",
    srcs = [
        "errors.go",
        "fit.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/raster",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "raster_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":raster"],
)
