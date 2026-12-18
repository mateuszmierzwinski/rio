load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The OS side of internal/daemon: processes, signals, pidfiles, the clock.
go_library(
    name = "daemonos",
    srcs = ["daemonos.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/daemonos",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/adapters/proc",
        "//userland/quokkaos/internal/daemon",
    ],
)

go_test(
    name = "daemonos_test",
    srcs = ["daemonos_test.go"],
    embed = [":daemonos"],
    deps = ["//userland/quokkaos/internal/daemon"],
)
