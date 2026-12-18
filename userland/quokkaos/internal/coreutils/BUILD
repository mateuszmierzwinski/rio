load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# coreutils: the base the classic commands share (Tool, Env, the FS and
# System ports, input and /etc/passwd helpers). The commands are in the
# packages below, joined into /bin/coreutils by cmd/coreutils.
go_library(
    name = "coreutils",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
        "output.go",
        "quote.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "coreutils_test",
    size = "small",
    srcs = ["utils_test.go"],
    deps = [
        ":coreutils",
        "//userland/quokkaos/internal/coreutils/coretest",
    ],
)
