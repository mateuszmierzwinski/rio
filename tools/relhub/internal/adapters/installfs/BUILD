load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The board's disk as rio-get uses it: the directory programs are installed
# into, and the state directory that remembers what is installed.
go_library(
    name = "installfs",
    srcs = [
        "errors.go",
        "programs.go",
        "state.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/adapters/installfs",
    visibility = ["//tools/relhub:__subpackages__"],
    deps = [
        "//tools/relhub/internal/client",
        "//tools/relhub/internal/manifest",
    ],
)

go_test(
    name = "installfs_test",
    size = "small",
    srcs = [
        "programs_test.go",
        "state_test.go",
    ],
    embed = [":installfs"],
    deps = [
        "//tools/relhub/internal/client",
        "//tools/relhub/internal/manifest",
    ],
)
