load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The supervisor: start a runlevel in dependency order, keep services
# running, answer rc. Everything it touches outside itself is a port, which
# is what lets the start order, the readiness gating and the restart
# behaviour be tested with no processes and no sockets — this runs as PID 1,
# where a bug is a board that does not boot rather than a failed test.
go_library(
    name = "initd",
    srcs = [
        "errors.go",
        "initd.go",
        "interfaces.go",
        "models.go",
        "reap.go",
        "serve.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/initd",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/control",
        "//userland/quokkaos/internal/graph",
        "//userland/quokkaos/internal/ready",
        "//userland/quokkaos/internal/service",
        "//userland/quokkaos/internal/supervise",
    ],
)

go_test(
    name = "initd_test",
    srcs = ["initd_test.go"],
    embed = [":initd"],
    deps = [
        "//userland/quokkaos/internal/control",
        "//userland/quokkaos/internal/graph",
        "//userland/quokkaos/internal/service",
        "//userland/quokkaos/internal/supervise",
    ],
)
