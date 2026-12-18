load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# The composition root of the board daemon (Rule 7.3): flags, the real
# filesystem, the real clock, the socket.
go_library(
    name = "qmcd_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/tools/qmc/cmd/qmcd",
    visibility = ["//visibility:private"],
    deps = [
        "//tools/qmc/internal/adapters/procsource",
        "//tools/qmc/internal/adapters/runtimesource",
        "//tools/qmc/internal/api",
        "//tools/qmc/internal/httpd",
        "//tools/qmc/internal/metrics",
        "//tools/qmc/internal/proto",
        "//tools/qmc/internal/version",
    ],
)

# The board binary. Built for linux/riscv64 and statically linked, because
# it runs on a kernel with no dynamic loader and no libc — the same shape
# as //tools/boardfs:boardfsd, which this follows deliberately.
go_binary(
    name = "qmcd",
    embed = [":qmcd_lib"],
    goarch = "riscv64",
    goos = "linux",
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The same daemon for this workstation's own architecture: it is how the
# black-box suites and the CVE suite run it, and how a person can see what
# the console will show before a board is involved. The real /proc exists
# here, so the memory and CPU sources actually answer.
go_binary(
    name = "qmcd_host",
    embed = [":qmcd_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

go_test(
    name = "qmcd_test",
    size = "small",
    srcs = ["main_test.go"],
    embed = [":qmcd_lib"],
    deps = [
        "//tools/qmc/internal/api",
        "//tools/qmc/internal/httpd",
        "//tools/qmc/internal/proto",
    ],
)
