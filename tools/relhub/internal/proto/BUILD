load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# What travels between the hub and its two clients: paths, form fields and
# the index document. One copy, so the three programs cannot drift apart.
go_library(
    name = "proto",
    srcs = [
        "models.go",
        "proto.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/proto",
    visibility = ["//tools/relhub:__subpackages__"],
    deps = ["//tools/relhub/internal/manifest"],
)

go_test(
    name = "proto_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":proto"],
    deps = ["//tools/relhub/internal/manifest"],
)
