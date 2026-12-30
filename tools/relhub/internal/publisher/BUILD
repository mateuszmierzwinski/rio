load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# relsign's business logic: make a key, sign a release, publish it. The
# private key is read, used and zeroed inside one call.
go_library(
    name = "publisher",
    srcs = [
        "interfaces.go",
        "models.go",
        "output.go",
        "service.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/publisher",
    visibility = ["//tools/relhub:__subpackages__"],
    deps = [
        "//tools/relhub/internal/keys",
        "//tools/relhub/internal/manifest",
        "//tools/relhub/internal/proto",
    ],
)

go_test(
    name = "publisher_test",
    size = "small",
    srcs = [
        "fake_test.go",
        "output_test.go",
        "service_test.go",
        "utils_test.go",
    ],
    embed = [":publisher"],
    deps = [
        "//tools/relhub/internal/keys",
        "//tools/relhub/internal/manifest",
        "//tools/relhub/internal/proto",
    ],
)
