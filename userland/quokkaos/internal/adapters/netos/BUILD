load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# netos: nettools' ports over the running kernel (netlink, /proc/net, ping sockets).
go_library(
    name = "netos",
    srcs = [
        "change.go",
        "owners.go",
        "ping.go",
        "system.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/netos",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/netinfo",
        "//userland/quokkaos/internal/nettools",
    ],
)

go_test(
    name = "netos_test",
    size = "small",
    srcs = [
        "change_test.go",
        "cve_test.go",
        "netos_test.go",
        "owners_test.go",
        "utils_test.go",
    ],
    embed = [":netos"],
    deps = ["//userland/quokkaos/internal/nettools"],
)

# The same tests built for the board (manual: they cannot run on the host).
# Build: bazel build --@bazel_tools//tools/test:incompatible_use_default_test_toolchain=false <this target>
# Copied to the VisionFive 2 and run there, they hold minikern's ping sockets,
# socket timeouts and netlink addresses to what Linux does on the host.
go_test(
    name = "netos_board_test",
    size = "small",
    srcs = [
        "change_test.go",
        "cve_test.go",
        "netos_test.go",
        "owners_test.go",
        "utils_test.go",
    ],
    embed = [":netos"],
    goarch = "riscv64",
    goos = "linux",
    pure = "on",
    static = "on",
    tags = ["manual"],
    deps = ["//userland/quokkaos/internal/nettools"],
)
