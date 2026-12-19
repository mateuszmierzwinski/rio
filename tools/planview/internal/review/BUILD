load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "review",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
        "service.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/planview/internal/review",
    visibility = ["//tools/planview:__subpackages__"],
)

go_test(
    name = "review_test",
    size = "small",
    srcs = [
        "service_test.go",
        "utils_test.go",
    ],
    embed = [":review"],
)
