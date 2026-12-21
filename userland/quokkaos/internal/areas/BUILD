load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "areas",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
        "service.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/areas",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "areas_test",
    srcs = [
        "service_test.go",
        "utils_test.go",
    ],
    embed = [":areas"],
)
