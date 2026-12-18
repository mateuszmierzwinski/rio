load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

# sshd: QuokkaOS's SSH server (internal/sshd) — public-key logins, the shell per session.
go_library(
    name = "sshd_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/sshd",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/osfs",
        "//userland/quokkaos/internal/sftp",
        "//userland/quokkaos/internal/sshd",
    ],
)

go_binary(
    name = "sshd",
    embed = [":sshd_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "sshd_riscv64",
    embed = [":sshd_lib"],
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
