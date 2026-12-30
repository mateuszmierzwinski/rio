load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The trusted publisher keys of a machine: a directory of *.pub files, read
# once at start. Used by the hub and by the board alike.
go_library(
    name = "keydir",
    srcs = [
        "errors.go",
        "keydir.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/adapters/keydir",
    visibility = ["//tools/relhub:__subpackages__"],
    deps = [
        "//tools/relhub/internal/keys",
        "//tools/relhub/internal/trust",
    ],
)

go_test(
    name = "keydir_test",
    size = "small",
    srcs = ["keydir_test.go"],
    embed = [":keydir"],
    deps = ["//tools/relhub/internal/keys"],
)
