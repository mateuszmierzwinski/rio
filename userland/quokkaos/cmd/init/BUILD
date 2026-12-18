load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

# init, PID 1. The composition root: the only package permitted to name
# concrete types, where the whole dependency graph is wired.
go_library(
    name = "init_lib",
    srcs = [
        "main.go",
        "scripts.go",
        "serve.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/init",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/osfs",
        "//userland/quokkaos/internal/adapters/proc",
        "//userland/quokkaos/internal/adapters/rcstate",
        "//userland/quokkaos/internal/adapters/shellos",
        "//userland/quokkaos/internal/boot",
        "//userland/quokkaos/internal/control",
        "//userland/quokkaos/internal/deptree",
        "//userland/quokkaos/internal/graph",
        "//userland/quokkaos/internal/openrc",
        "//userland/quokkaos/internal/runlevel",
        "//userland/quokkaos/internal/shell/port",
    ],
)

# Pure static, because it runs on a kernel with no dynamic loader and no
# libc — and because it is PID 1, where a missing interpreter is a board
# that panics on boot rather than a program that fails to start.
go_binary(
    name = "init",
    embed = [":init_lib"],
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
    name = "init_riscv64",
    embed = [":init_lib"],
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
