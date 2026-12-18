load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The host half's client. It is the only package that uses net/http, and
# it is never linked into the board daemon.
go_library(
    name = "boardapi",
    srcs = [
        "boardapi.go",
        "errors.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/qmc/internal/adapters/boardapi",
    visibility = ["//tools/qmc:__subpackages__"],
    deps = [
        "//tools/qmc/internal/console",
        "//tools/qmc/internal/proto",
    ],
)

go_test(
    name = "boardapi_test",
    size = "small",
    srcs = ["boardapi_test.go"],
    embed = [":boardapi"],
    deps = ["//tools/qmc/internal/proto"],
)
