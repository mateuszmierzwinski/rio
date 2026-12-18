load("@io_bazel_rules_go//go:def.bzl", "go_library")

# The shell's ports: what the evaluator drives processes, files and signals
# through. internal/adapters/shellos is the OS side.
go_library(
    name = "port",
    srcs = [
        "interfaces.go",
        "models.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/shell/port",
    visibility = ["//userland/quokkaos:__subpackages__"],
)
