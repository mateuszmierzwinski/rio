load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

# vncd: the board's framebuffer over VNC, view only, a QuokkaOS service.
go_library(
    name = "vncd_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/vncd",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/fbdev",
        "//userland/quokkaos/internal/adapters/inputarea",
        "//userland/quokkaos/internal/adapters/passfile",
        "//userland/quokkaos/internal/rfb",
    ],
)

go_binary(
    name = "vncd",
    embed = [":vncd_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "vncd_riscv64",
    embed = [":vncd_lib"],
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
