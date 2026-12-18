load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "sshd",
    srcs = [
        "errors.go",
        "interfaces.go",
        "keys.go",
        "models.go",
        "runner.go",
        "server.go",
        "session.go",
        "terminal.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/sshd",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "@org_golang_x_crypto//ssh",
        "@org_golang_x_sys//unix",
    ],
)

go_test(
    name = "sshd_test",
    srcs = ["sshd_test.go"],
    embed = [":sshd"],
    deps = ["@org_golang_x_crypto//ssh"],
)
