load("@io_bazel_rules_go//go:def.bzl", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_test(
    name = "e2e_test",
    size = "large",
    srcs = ["e2e_test.go"],
    deps = ["//userland/quokkaos/fssd/test/stack"],
)
