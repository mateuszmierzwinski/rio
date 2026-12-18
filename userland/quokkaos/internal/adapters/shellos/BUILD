load("@io_bazel_rules_go//go:def.bzl", "go_library")

# The OS side of the shell's ports: processes, files, signals.
go_library(
    name = "shellos",
    srcs = [
        "access.go",
        "shellos.go",
        "terminal.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/shellos",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/shell/port",
        "@org_golang_x_sys//unix",
    ],
)
