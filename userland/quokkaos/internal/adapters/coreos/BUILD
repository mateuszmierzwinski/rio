load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# coreos: the coreutils FS and System ports over the running kernel.
go_library(
    name = "coreos",
    srcs = [
        "fs.go",
        "system.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/coreos",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/adapters/rawterm",
        "//userland/quokkaos/internal/coreutils",
    ],
)

go_test(
    name = "coreos_test",
    size = "small",
    srcs = ["coreos_test.go"],
    embed = [":coreos"],
)
