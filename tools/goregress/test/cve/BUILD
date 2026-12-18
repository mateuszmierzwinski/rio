load("@io_bazel_rules_go//go:def.bzl", "go_test")

# goregress's CVE regression suite (CLAUDE.md Rule 25): host-key verification
# and output bounds, against a real SSH server on loopback.
go_test(
    name = "cve_test",
    size = "large",
    srcs = ["cve_test.go"],
    deps = [
        "//tools/goregress/internal/adapters/sshboard",
        "//tools/goregress/internal/core/regress",
        "@org_golang_x_crypto//ssh",
        "@org_golang_x_crypto//ssh/knownhosts",
    ],
)
