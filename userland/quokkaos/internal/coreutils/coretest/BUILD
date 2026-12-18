load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# coretest: an in-memory file system and a fake machine for the commands' tests.
go_library(
    name = "coretest",
    testonly = True,
    srcs = [
        "memfs.go",
        "memfs_ops.go",
        "run.go",
        "sys.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["//userland/quokkaos/internal/coreutils"],
)

go_test(
    name = "coretest_test",
    size = "small",
    srcs = ["memfs_test.go"],
    embed = [":coretest"],
)
