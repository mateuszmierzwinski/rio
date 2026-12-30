load("@io_bazel_rules_go//go:def.bzl", "go_test")

# relhub's CVE regression suite (CLAUDE.md Rule 25). Black-box, in its own
# package: it attacks the real hub on a loopback socket as a publisher
# without rights and as an anonymous caller, and points the real client at a
# hub that lies. Nothing is mocked.
#
# It is NOT tagged manual: it needs no hardware and no network beyond
# loopback, so it runs with every other test.
go_test(
    name = "cve_test",
    size = "large",
    srcs = [
        "client_test.go",
        "hub_test.go",
        "secrets_test.go",
    ],
    deps = [
        "//tools/relhub/internal/api",
        "//tools/relhub/internal/client",
        "//tools/relhub/internal/manifest",
        "//tools/relhub/internal/proto",
        "//tools/relhub/internal/trust",
        "//tools/relhub/test/harness",
    ],
)
