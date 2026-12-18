load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# init for OpenRC scripts: runlevels in dependency order through openrc-run.
go_library(
    name = "boot",
    srcs = [
        "boot.go",
        "interfaces.go",
        "models.go",
        "serve.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/boot",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/control",
        "//userland/quokkaos/internal/graph",
        "//userland/quokkaos/internal/openrc",
        "//userland/quokkaos/internal/service",
    ],
)

go_test(
    name = "boot_test",
    srcs = ["boot_test.go"],
    embed = [":boot"],
    deps = [
        "//userland/quokkaos/internal/control",
        "//userland/quokkaos/internal/graph",
        "//userland/quokkaos/internal/openrc",
        "//userland/quokkaos/internal/service",
    ],
)
