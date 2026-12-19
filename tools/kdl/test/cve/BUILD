load("@io_bazel_rules_go//go:def.bzl", "go_test")

# kdl's CVE regression suite (CLAUDE.md Rule 25): the machine at the other end
# of the UART is not trusted.
go_test(
    name = "cve_test",
    size = "small",
    srcs = ["cve_test.go"],
    deps = [
        "//tools/kdl/internal/adapters/uart",
        "//tools/kdl/internal/core/debugger",
    ],
)
