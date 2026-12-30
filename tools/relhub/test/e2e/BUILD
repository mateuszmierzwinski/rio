load("@io_bazel_rules_go//go:def.bzl", "go_test")

# The product end to end on loopback: publish with relsign's core, read the
# page and the index, install and update with rio-get's core, refuse a
# downgrade. No hardware and no network beyond loopback, so it is not manual.
go_test(
    name = "e2e_test",
    size = "large",
    srcs = ["e2e_test.go"],
    deps = [
        "//tools/relhub/internal/client",
        "//tools/relhub/internal/proto",
        "//tools/relhub/test/harness",
    ],
)
