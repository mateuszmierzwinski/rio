load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# nettools: ifconfig, route, netstat, arp and ping, net-tools and iputils style.
go_library(
    name = "nettools",
    srcs = [
        "arp.go",
        "errors.go",
        "ifconfig.go",
        "interfaces.go",
        "interfaces_gather.go",
        "models.go",
        "netstat.go",
        "output.go",
        "ping.go",
        "route.go",
        "tools.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/nettools",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/getopt",
        "//userland/quokkaos/internal/netinfo",
    ],
)

go_test(
    name = "nettools_test",
    size = "small",
    srcs = [
        "fakes_test.go",
        "ping_test.go",
        "tools_test.go",
        "utils_test.go",
    ],
    embed = [":nettools"],
    deps = ["//userland/quokkaos/internal/netinfo"],
)
