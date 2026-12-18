load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

# rc: service control. Two kinds of subcommand — the symlink ones work with
# init not running, which is what makes them usable from a rescue shell.
go_library(
    name = "rc_lib",
    srcs = [
        "ask.go",
        "links.go",
        "main.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/rc",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/rclinks",
        "//userland/quokkaos/internal/control",
        "//userland/quokkaos/internal/rctools",
        "//userland/quokkaos/internal/runlevel",
    ],
)

go_binary(
    name = "rc",
    embed = [":rc_lib"],
    gc_linkopts = [
        "-s",
        "-w",
    ],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "rc_riscv64",
    embed = [":rc_lib"],
    gc_linkopts = [
        "-s",
        "-w",
    ],
    goarch = "riscv64",
    goos = "linux",
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)
