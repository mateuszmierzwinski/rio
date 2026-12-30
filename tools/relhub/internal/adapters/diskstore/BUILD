load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The hub's releases on disk: one directory per name/version/target, made
# visible by a single rename.
go_library(
    name = "diskstore",
    srcs = [
        "diskstore.go",
        "staged.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/adapters/diskstore",
    visibility = ["//tools/relhub:__subpackages__"],
    deps = [
        "//tools/relhub/internal/hub",
        "//tools/relhub/internal/manifest",
        "//tools/relhub/internal/proto",
    ],
)

go_test(
    name = "diskstore_test",
    size = "small",
    srcs = [
        "diskstore_test.go",
        "utils_test.go",
    ],
    embed = [":diskstore"],
    deps = [
        "//tools/relhub/internal/hub",
        "//tools/relhub/internal/manifest",
        "//tools/relhub/internal/proto",
    ],
)
