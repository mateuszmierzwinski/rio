load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# supervise-daemon: init's supervision (restart, backoff, readiness, logs)
# for one service, as a program service scripts run.
go_library(
    name = "supervise-daemon_lib",
    srcs = [
        "main.go",
        "run.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/supervise-daemon",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/daemonos",
        "//userland/quokkaos/internal/adapters/osfs",
        "//userland/quokkaos/internal/adapters/proc",
        "//userland/quokkaos/internal/daemon",
        "//userland/quokkaos/internal/logfile",
        "//userland/quokkaos/internal/openrc",
        "//userland/quokkaos/internal/ready",
    ],
)

go_binary(
    name = "supervise-daemon",
    embed = [":supervise-daemon_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

go_binary(
    name = "supervise-daemon_riscv64",
    embed = [":supervise-daemon_lib"],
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

# Runs the real binary on the host: start, readiness, restart after a
# crash, status and stop.
go_test(
    name = "supervise-daemon_test",
    size = "medium",
    srcs = ["supervise_test.go"],
    data = [":supervise-daemon"],
    embed = [":supervise-daemon_lib"],
)
