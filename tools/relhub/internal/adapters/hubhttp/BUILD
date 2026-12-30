load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The hub over HTTP, from the outside: the board's reader (index, download)
# and the publisher's uploader. One host, bounded answers, bounded time.
go_library(
    name = "hubhttp",
    srcs = [
        "endpoint.go",
        "errors.go",
        "hub.go",
        "models.go",
        "uploader.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/adapters/hubhttp",
    visibility = ["//tools/relhub:__subpackages__"],
    deps = [
        "//tools/relhub/internal/client",
        "//tools/relhub/internal/manifest",
        "//tools/relhub/internal/proto",
        "//tools/relhub/internal/publisher",
    ],
)

go_test(
    name = "hubhttp_test",
    size = "small",
    srcs = [
        "hub_test.go",
        "uploader_test.go",
        "utils_test.go",
    ],
    embed = [":hubhttp"],
    deps = [
        "//tools/relhub/internal/manifest",
        "//tools/relhub/internal/proto",
    ],
)
