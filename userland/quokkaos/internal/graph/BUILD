load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The start order. Depends on the service shape and nothing else, so the
# ordering rules — the easiest thing in an init system to get subtly wrong —
# are tested with no filesystem in the way.
go_library(
    name = "graph",
    srcs = [
        "cycles.go",
        "errors.go",
        "graph.go",
        "models.go",
        "startset.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/graph",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["//userland/quokkaos/internal/service"],
)

go_test(
    name = "graph_test",
    srcs = ["graph_test.go"],
    embed = [":graph"],
    deps = ["//userland/quokkaos/internal/service"],
)
