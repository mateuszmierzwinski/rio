load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# The composition root of the publisher's tool (Rule 7.3).
go_library(
    name = "relsign_lib",
    srcs = [
        "errors.go",
        "main.go",
        "models.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/cmd/relsign",
    visibility = ["//visibility:private"],
    deps = [
        "//tools/relhub/internal/adapters/hubhttp",
        "//tools/relhub/internal/adapters/localfiles",
        "//tools/relhub/internal/publisher",
        "//tools/relhub/internal/version",
    ],
)

# relsign, for the publisher's workstation.
go_binary(
    name = "relsign",
    embed = [":relsign_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

go_test(
    name = "relsign_test",
    size = "small",
    srcs = ["main_test.go"],
    embed = [":relsign_lib"],
)
