load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

# start-stop-daemon: starts and stops daemons for service scripts.
go_library(
    name = "start-stop-daemon_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/start-stop-daemon",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/daemonos",
        "//userland/quokkaos/internal/adapters/osfs",
        "//userland/quokkaos/internal/daemon",
    ],
)

go_binary(
    name = "start-stop-daemon",
    embed = [":start-stop-daemon_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

go_binary(
    name = "start-stop-daemon_riscv64",
    embed = [":start-stop-daemon_lib"],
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
