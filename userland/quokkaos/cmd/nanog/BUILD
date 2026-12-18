load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

# nanog: the terminal text editor (/bin/nanog, /bin/nano links to it).
go_library(
    name = "nanog_lib",
    srcs = [
        "files.go",
        "main.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/nanog",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/rawterm",
        "//userland/quokkaos/internal/nanog",
    ],
)

go_binary(
    name = "nanog",
    embed = [":nanog_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "nanog_riscv64",
    embed = [":nanog_lib"],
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
