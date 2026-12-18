load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# A supervised service's shape and its restart arithmetic: no filesystem, no
# process, no socket. (Its TOML reader went with init's TOML mode.)
go_library(
    name = "service",
    srcs = [
        "errors.go",
        "models.go",
        "service.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/service",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "service_test",
    srcs = ["service_test.go"],
    embed = [":service"],
)
