load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# OpenRC's dependency tree: depend() evaluated (and cached) into service
# files for internal/graph.
go_library(
    name = "deptree",
    srcs = [
        "deptree.go",
        "interfaces.go",
        "models.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/deptree",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/openrc",
        "//userland/quokkaos/internal/service",
    ],
)

go_test(
    name = "deptree_test",
    srcs = ["deptree_test.go"],
    embed = [":deptree"],
    deps = [
        "//userland/quokkaos/internal/graph",
        "//userland/quokkaos/internal/openrc",
    ],
)
