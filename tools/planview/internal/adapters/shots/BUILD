load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "shots",
    srcs = ["shots.go"],
    importpath = "mattmierzwinski.com/rio/tools/planview/internal/adapters/shots",
    visibility = ["//tools/planview:__subpackages__"],
)

go_test(
    name = "shots_test",
    size = "small",
    srcs = ["shots_test.go"],
    embed = [":shots"],
)
