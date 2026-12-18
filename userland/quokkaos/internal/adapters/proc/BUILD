load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The only place in QuokkaOS that forks. Deliberately thin: whether and when
# to start a service is decided in pure code, and this does nothing but carry
# that decision to the kernel.
go_library(
    name = "proc",
    srcs = [
        "proc.go",
        "reaper.go",
        "scripts.go",
        "user.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/proc",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/initd",
        "//userland/quokkaos/internal/supervise",
    ],
)

go_test(
    name = "proc_test",
    srcs = ["user_test.go"],
    embed = [":proc"],
)
