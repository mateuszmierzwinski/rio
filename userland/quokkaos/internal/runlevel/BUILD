load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# Names, instances and runlevels. Everything goes through the Files port, so
# the tests state the contract with a fake rather than against this
# workstation's filesystem — which matters because the symlink syscalls this
# design rests on are not implemented by the kernel yet.
go_library(
    name = "runlevel",
    srcs = [
        "enabled.go",
        "errors.go",
        "interfaces.go",
        "runlevel.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/runlevel",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "runlevel_test",
    srcs = ["runlevel_test.go"],
    embed = [":runlevel"],
)
