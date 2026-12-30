load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The publisher's disk: secret files (the private key, the token), new key
# pairs, and the artifact to release.
go_library(
    name = "localfiles",
    srcs = [
        "errors.go",
        "localfiles.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/adapters/localfiles",
    visibility = ["//tools/relhub:__subpackages__"],
    deps = ["//tools/relhub/internal/publisher"],
)

go_test(
    name = "localfiles_test",
    size = "small",
    srcs = ["localfiles_test.go"],
    embed = [":localfiles"],
)
