load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# coreutils: QuokkaOS's classic commands (coreutils, grep, sed) in one
# binary, run by the name it is linked as.
go_library(
    name = "coreutils_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/coreutils",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/coreos",
        "//userland/quokkaos/internal/adapters/rawterm",
        "//userland/quokkaos/internal/coreutils",
        "//userland/quokkaos/internal/coreutils/codec",
        "//userland/quokkaos/internal/coreutils/fields",
        "//userland/quokkaos/internal/coreutils/fileinfo",
        "//userland/quokkaos/internal/coreutils/fileops",
        "//userland/quokkaos/internal/coreutils/lines",
        "//userland/quokkaos/internal/coreutils/sysinfo",
        "//userland/quokkaos/internal/grep",
        "//userland/quokkaos/internal/sed",
    ],
)

go_binary(
    name = "coreutils",
    embed = [":coreutils_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "coreutils_riscv64",
    embed = [":coreutils_lib"],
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
    name = "coreutils_test",
    size = "small",
    srcs = ["main_test.go"],
    embed = [":coreutils_lib"],
    deps = [
        "//userland/quokkaos/internal/coreutils",
        "//userland/quokkaos/internal/coreutils/codec",
        "//userland/quokkaos/internal/coreutils/fields",
        "//userland/quokkaos/internal/coreutils/fileinfo",
        "//userland/quokkaos/internal/coreutils/fileops",
        "//userland/quokkaos/internal/coreutils/lines",
        "//userland/quokkaos/internal/coreutils/sysinfo",
        "//userland/quokkaos/internal/grep",
        "//userland/quokkaos/internal/sed",
    ],
)
