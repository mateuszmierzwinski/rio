load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

# fssd's own TFTP server (RFC 1350, 2347-2349, 7440): read-only, serving the
# boot share for network boot. Standard library only; no TFTP library.
go_library(
    name = "tftp",
    srcs = [
        "errors.go",
        "interfaces.go",
        "limiter.go",
        "models.go",
        "netascii.go",
        "output.go",
        "peers.go",
        "server.go",
        "socket.go",
        "transfer.go",
        "utils.go",
        "window.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/proto/tftp",
    deps = [
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)

# Unit tests, end-to-end tests over 127.0.0.1 and the Rule 25 CVE suite
# (cve_test.go) against a real localfs boot share in a temporary directory.
go_test(
    name = "tftp_test",
    size = "medium",
    srcs = [
        "cve_test.go",
        "helpers_test.go",
        "limiter_test.go",
        "netascii_test.go",
        "output_test.go",
        "peers_test.go",
        "server_test.go",
        "utils_test.go",
        "window_test.go",
    ],
    embed = [":tftp"],
    deps = [
        "//userland/quokkaos/fssd/internal/adapters/localfs",
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)
