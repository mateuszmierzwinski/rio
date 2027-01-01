load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# portald: the welcome page of RIO's hotspot and the name service that leads
# guests to it (plan E4.35). A QuokkaOS service.
go_library(
    name = "portald_lib",
    srcs = [
        "adapters.go",
        "controller.go",
        "errors.go",
        "interfaces.go",
        "main.go",
        "models.go",
        "names.go",
        "output.go",
        "utils.go",
    ],
    embedsrcs = [
        "web/logo.webp",
        "web/page.html",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/portald",
    visibility = ["//visibility:private"],
    deps = [
        "@com_github_gin_gonic_gin//:gin",
    ],
)

go_binary(
    name = "portald",
    embed = [":portald_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "portald_riscv64",
    embed = [":portald_lib"],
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
    name = "portald_test",
    size = "small",
    srcs = [
        "controller_test.go",
        "cve_test.go",
        "names_test.go",
        "utils_test.go",
    ],
    embed = [":portald_lib"],
    deps = ["@com_github_gin_gonic_gin//:gin"],
)
