load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The one check of a release's signature against the keys a machine holds,
# used by the hub (before it stores) and by the board (before it installs).
go_library(
    name = "trust",
    srcs = [
        "errors.go",
        "interfaces.go",
        "ring.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/trust",
    visibility = ["//tools/relhub:__subpackages__"],
    deps = [
        "//tools/relhub/internal/keys",
        "//tools/relhub/internal/manifest",
    ],
)

go_test(
    name = "trust_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":trust"],
    deps = [
        "//tools/relhub/internal/keys",
        "//tools/relhub/internal/manifest",
    ],
)
