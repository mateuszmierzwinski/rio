load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The security manager (Bluetooth Core Specification, Vol 3 Part H): the
# initiator's half of low-energy legacy pairing without a passkey, checked
# against the specification's own samples. Pure.
go_library(
    name = "smp",
    srcs = [
        "errors.go",
        "models.go",
        "pairing.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/smp",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "smp_test",
    size = "small",
    srcs = [
        "pairing_test.go",
        "utils_test.go",
    ],
    embed = [":smp"],
)
