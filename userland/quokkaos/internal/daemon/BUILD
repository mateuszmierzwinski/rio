load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The decisions of start-stop-daemon and supervise-daemon.
go_library(
    name = "daemon",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
        "retry.go",
        "ssd.go",
        "supervise.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/daemon",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/graph",
        "//userland/quokkaos/internal/initd",
        "//userland/quokkaos/internal/ready",
        "//userland/quokkaos/internal/service",
        "//userland/quokkaos/internal/supervise",
    ],
)

go_test(
    name = "daemon_test",
    srcs = ["daemon_test.go"],
    embed = [":daemon"],
)
