load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")
load("//:version.bzl", "RIO_VERSION")

# MAJOR.MINOR.BUILD (CLAUDE.md Rule 28): the series is the repository's one
# constant, the build is the unix timestamp of a `--stamp` build. All three
# binaries read it from here, so there is exactly one copy of the series.
go_library(
    name = "version",
    srcs = ["version.go"],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/version",
    visibility = ["//tools/relhub:__subpackages__"],
    x_defs = {
        "series": RIO_VERSION,
        "build": "{BUILD_TIMESTAMP}",
    },
)

go_test(
    name = "version_test",
    size = "small",
    srcs = ["version_test.go"],
    embed = [":version"],
)
