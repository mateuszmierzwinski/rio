load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "tty",
    srcs = [
        "errors.go",
        "interfaces.go",
        "sys.go",
        "tty.go",
    ],
    importpath = "mattmierzwinski.com/rio/lib/go/termkit/tty",
    visibility = ["//visibility:public"],
    deps = [
        "//lib/go/termkit/term",
    ],
)

go_test(
    name = "tty_test",
    srcs = ["tty_test.go"],
    embed = [":tty"],
    deps = [
        "//lib/go/termkit/term",
    ],
)
