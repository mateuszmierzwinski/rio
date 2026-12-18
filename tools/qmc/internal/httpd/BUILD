load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The daemon's transport: the subset of HTTP/1.1 it speaks, hand-written
# rather than net/http — see the package comment for why that is a
# deliberate choice on a from-scratch kernel rather than an exercise.
go_library(
    name = "httpd",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
        "server.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/qmc/internal/httpd",
    visibility = ["//tools/qmc:__subpackages__"],
    deps = [
        "//tools/qmc/internal/api",
        "//tools/qmc/internal/proto",
    ],
)

go_test(
    name = "httpd_test",
    size = "small",
    srcs = [
        "server_test.go",
        "utils_test.go",
    ],
    embed = [":httpd"],
    deps = [
        "//tools/qmc/internal/api",
        "//tools/qmc/internal/proto",
    ],
)
