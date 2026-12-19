load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "debugger",
    srcs = [
        "dump.go",
        "errors.go",
        "interfaces.go",
        "models.go",
        "output.go",
        "session.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/kdl/internal/core/debugger",
    visibility = ["//tools/kdl:__subpackages__"],
)

go_test(
    name = "debugger_test",
    size = "small",
    srcs = [
        "dump_test.go",
        "fake_test.go",
        "output_test.go",
        "session_test.go",
        "utils_test.go",
    ],
    embed = [":debugger"],
)
