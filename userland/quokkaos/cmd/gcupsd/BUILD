load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# gcupsd: RIO's print service (plan E5.7): printers, jobs, IPP for the
# machine's own programs, and each job sent to its printer in a format the
# printer takes. A QuokkaOS service.
go_library(
    name = "gcupsd_lib",
    srcs = [
        "adapters.go",
        "controller.go",
        "errors.go",
        "handlers.go",
        "interfaces.go",
        "main.go",
        "models.go",
        "output.go",
        "token.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/gcupsd",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/ipp",
        "//userland/quokkaos/internal/printing",
        "@com_github_gin_gonic_gin//:gin",
    ],
)

go_binary(
    name = "gcupsd",
    embed = [":gcupsd_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "gcupsd_riscv64",
    embed = [":gcupsd_lib"],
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
    name = "gcupsd_test",
    size = "small",
    srcs = [
        "adapters_test.go",
        "controller_test.go",
        "cve_test.go",
    ],
    embed = [":gcupsd_lib"],
    deps = [
        "//userland/quokkaos/internal/ipp",
        "//userland/quokkaos/internal/printing",
        "//userland/quokkaos/internal/raster",
        "@com_github_gin_gonic_gin//:gin",
    ],
)
