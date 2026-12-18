load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

# The S3 protocol server: our own S3 REST + Signature V4 implementation
# (stdlib only), buckets = shares, keys = paths in a share's fsys.Tree.

go_library(
    name = "s3",
    srcs = [
        "buckets.go",
        "chunked.go",
        "deletes.go",
        "errors.go",
        "etags.go",
        "interfaces.go",
        "list_handlers.go",
        "listener.go",
        "listing.go",
        "models.go",
        "multipart.go",
        "multipart_handlers.go",
        "objects.go",
        "output.go",
        "payload.go",
        "put.go",
        "router.go",
        "server.go",
        "sigv4.go",
        "utils.go",
        "xmlbody.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/proto/s3",
    deps = [
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)

go_test(
    name = "s3_test",
    size = "small",
    srcs = [
        "buckets_test.go",
        "cve_test.go",
        "deletes_test.go",
        "errors_test.go",
        "etags_test.go",
        "harness_test.go",
        "list_handlers_test.go",
        "listener_test.go",
        "listing_test.go",
        "multipart_test.go",
        "objects_test.go",
        "payload_test.go",
        "put_test.go",
        "router_test.go",
        "server_test.go",
        "sigv4_test.go",
        "utils_test.go",
        "xmlbody_test.go",
    ],
    embed = [":s3"],
    deps = [
        "//userland/quokkaos/fssd/internal/adapters/localfs",
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)
