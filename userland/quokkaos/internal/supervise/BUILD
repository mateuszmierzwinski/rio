load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# What happens when a service's process exits. It holds no process and reads
# no clock of its own — the decision is a function of the policy, the exit
# and the history — which is what makes the crash-loop arithmetic testable
# without waiting for real time to pass.
go_library(
    name = "supervise",
    srcs = [
        "models.go",
        "supervise.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/supervise",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["//userland/quokkaos/internal/service"],
)

go_test(
    name = "supervise_test",
    srcs = ["supervise_test.go"],
    embed = [":supervise"],
    deps = ["//userland/quokkaos/internal/service"],
)
