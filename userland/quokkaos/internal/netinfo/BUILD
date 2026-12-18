load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# netinfo: parsers for /proc/net and the netlink route family (Linux formats).
go_library(
    name = "netinfo",
    srcs = [
        "errors.go",
        "models.go",
        "netlink.go",
        "procnet.go",
        "request.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "netinfo_test",
    size = "small",
    srcs = [
        "netlink_test.go",
        "procnet_test.go",
        "request_test.go",
    ],
    embed = [":netinfo"],
)
