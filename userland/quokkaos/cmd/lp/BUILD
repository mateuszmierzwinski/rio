load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# lp: the print service's tools in one program (lp, lpstat, lpadmin,
# cancel, by the name it is run under). Each speaks IPP to gcupsd.
go_library(
    name = "lp_lib",
    srcs = [
        "client.go",
        "errors.go",
        "interfaces.go",
        "main.go",
        "tools.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/lp",
    visibility = ["//visibility:private"],
    deps = ["//userland/quokkaos/internal/ipp"],
)

go_binary(
    name = "lp",
    embed = [":lp_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "lp_riscv64",
    embed = [":lp_lib"],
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

go_test(
    name = "lp_test",
    size = "small",
    srcs = ["tools_test.go"],
    embed = [":lp_lib"],
    deps = ["//userland/quokkaos/internal/ipp"],
)
