load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

# fssd's own WebDAV server (RFC 4918 class 1 + 2): stdlib net/http and
# encoding/xml only — no WebDAV library, by the operator's rule.
go_library(
    name = "webdav",
    srcs = [
        "copymove.go",
        "dispatcher.go",
        "errors.go",
        "files.go",
        "ifheader.go",
        "interfaces.go",
        "listener.go",
        "lock.go",
        "locks.go",
        "models.go",
        "output.go",
        "preconditions.go",
        "propfind.go",
        "proppatch.go",
        "props.go",
        "server.go",
        "utils.go",
        "xmlbody.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/proto/webdav",
    deps = [
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)

go_test(
    name = "webdav_test",
    size = "small",
    srcs = [
        "cve_test.go",
        "e2e_test.go",
        "fakes_test.go",
        "parsers_test.go",
        "utils_test.go",
    ],
    embed = [":webdav"],
    deps = [
        "//userland/quokkaos/fssd/internal/adapters/localfs",
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)
