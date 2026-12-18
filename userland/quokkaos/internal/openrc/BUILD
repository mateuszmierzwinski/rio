load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# openrc-run: runs OpenRC service scripts in QuokkaOS's shell. See docs/openrc.md.
go_library(
    name = "openrc",
    srcs = [
        "checkpath.go",
        "daemon.go",
        "depend.go",
        "errors.go",
        "helpers.go",
        "interfaces.go",
        "models.go",
        "run.go",
        "script.go",
        "ssd.go",
        "state.go",
        "utils.go",
    ],
    embedsrcs = [
        "driver.sh",
        "prelude.sh",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/openrc",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/ready",
        "//userland/quokkaos/internal/service",
        "//userland/quokkaos/internal/shell",
        "//userland/quokkaos/internal/shell/port",
    ],
)

go_test(
    name = "openrc_test",
    srcs = [
        "checkpath_test.go",
        "cve_test.go",
        "openrc_test.go",
        "store_test.go",
    ],
    embed = [":openrc"],
    deps = [
        "//userland/quokkaos/internal/adapters/shellos",
        "//userland/quokkaos/internal/shell/port",
    ],
)
