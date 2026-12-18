load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The wire contract both ends agree on. It depends on nothing but the
# standard library, deliberately: it is the one package the console and the
# daemon share, so anything it pulled in would be pulled onto the board.
go_library(
    name = "proto",
    srcs = [
        "errors.go",
        "models.go",
        "proto.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/qmc/internal/proto",
    visibility = ["//tools/qmc:__subpackages__"],
)

go_test(
    name = "proto_test",
    size = "small",
    srcs = ["proto_test.go"],
    embed = [":proto"],
)
