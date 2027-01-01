load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# adb and fastboot in one program, by the name it is run under: Android's
# debugger and boot loader through the kernel's /dev/usbbulk (plan K10.4).
go_library(
    name = "adb_lib",
    srcs = [
        "errors.go",
        "interfaces.go",
        "keys.go",
        "main.go",
        "tools.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/adb",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/usbbulk",
        "//userland/quokkaos/internal/adb",
        "//userland/quokkaos/internal/fastboot",
    ],
)

go_binary(
    name = "adb",
    embed = [":adb_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "adb_riscv64",
    embed = [":adb_lib"],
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
    name = "adb_test",
    size = "small",
    srcs = ["tools_test.go"],
    embed = [":adb_lib"],
    deps = [
        "//userland/quokkaos/internal/adapters/usbbulk",
        "//userland/quokkaos/internal/fastboot",
    ],
)
