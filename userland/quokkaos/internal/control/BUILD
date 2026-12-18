load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The protocol between rc and init: a line of JSON each way over AF_UNIX,
# which the gap report established the kernel supports. The decode side is
# the surface anything able to open the socket can reach, so its tests are
# mostly rejections — including the over-long line, because an init that can
# be made to exhaust memory is an init that can be killed.
go_library(
    name = "control",
    srcs = [
        "client.go",
        "control.go",
        "models.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/control",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "control_test",
    srcs = ["control_test.go"],
    embed = [":control"],
)
