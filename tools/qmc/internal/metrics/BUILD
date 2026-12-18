load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The core: it knows about sources and snapshots, and about no transport,
# no file and no socket. It has no deps for that reason — not even on the
# wire package.
go_library(
    name = "metrics",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
        "service.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/qmc/internal/metrics",
    visibility = ["//tools/qmc:__subpackages__"],
)

go_test(
    name = "metrics_test",
    size = "small",
    srcs = [
        "service_test.go",
        "utils_test.go",
    ],
    embed = [":metrics"],
)
