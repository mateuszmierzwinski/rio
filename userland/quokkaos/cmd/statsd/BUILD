load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# statsd: the board's state as a web page (Gin), a QuokkaOS service.
go_library(
    name = "statsd_lib",
    srcs = [
        "controller.go",
        "interfaces.go",
        "main.go",
        "sampler.go",
    ],
    embedsrcs = [
        "web/index.html",
        "web/static/app.js",
        "web/static/fonts/OFL-plus-jakarta-sans.txt",
        "web/static/fonts/plus-jakarta-sans-latin.woff2",
        "web/static/style.css",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/statsd",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/procfs",
        "//userland/quokkaos/internal/adapters/sysarea",
        "//userland/quokkaos/internal/stats",
        "@com_github_gin_gonic_gin//:gin",
    ],
)

go_binary(
    name = "statsd",
    embed = [":statsd_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "statsd_riscv64",
    embed = [":statsd_lib"],
    gc_linkopts = [
        "-s",
        "-w",
    ],
    goarch = "riscv64",
    goos = "linux",
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

go_test(
    name = "statsd_test",
    srcs = ["controller_test.go"],
    embed = [":statsd_lib"],
    deps = ["//userland/quokkaos/internal/stats"],
)
