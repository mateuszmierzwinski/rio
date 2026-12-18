load("@io_bazel_rules_go//go:def.bzl", "go_test")

# QMC's CVE regression suite (CLAUDE.md Rule 25). It is a black-box suite
# in its own package: it starts the real daemon stack on a loopback socket
# and attacks it with raw TCP, and points the real console at a hostile
# stand-in daemon. Nothing here is mocked except the board itself.
#
# It is NOT tagged manual: it needs no hardware and no network beyond
# loopback, so it runs with every other test and a regression cannot hide
# behind a tag nobody passes.
go_test(
    name = "cve_test",
    size = "medium",
    srcs = ["cve_test.go"],
    deps = [
        "//lib/go/termkit/term",
        "//tools/qmc/internal/adapters/boardapi",
        "//tools/qmc/internal/adapters/procsource",
        "//tools/qmc/internal/adapters/runtimesource",
        "//tools/qmc/internal/api",
        "//tools/qmc/internal/console",
        "//tools/qmc/internal/httpd",
        "//tools/qmc/internal/metrics",
        "//tools/qmc/internal/proto",
    ],
)
