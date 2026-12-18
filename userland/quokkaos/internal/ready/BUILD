load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# When a service is actually up. The whole value of the dependency graph
# rests on this telling the truth: a PID existing says only that execve
# succeeded, and a dependent started on that races the service it needs.
go_library(
    name = "ready",
    srcs = ["ready.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/ready",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["//userland/quokkaos/internal/service"],
)

go_test(
    name = "ready_test",
    srcs = ["ready_test.go"],
    embed = [":ready"],
    deps = ["//userland/quokkaos/internal/service"],
)
