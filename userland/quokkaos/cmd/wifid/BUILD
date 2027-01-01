load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# wifid: the board's Wi-Fi adapter made ready (its firmware uploaded): the
# beginning of RIO's own Wi-Fi (plan K10.6). A QuokkaOS service.
go_library(
    name = "wifid_lib",
    srcs = [
        "adapters.go",
        "boot.go",
        "errors.go",
        "hotspot.go",
        "interfaces.go",
        "join.go",
        "main.go",
        "models.go",
        "service.go",
        "station.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/wifid",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/aicboot",
        "//userland/quokkaos/internal/aicfmac",
        "//userland/quokkaos/internal/wpa",
        "@org_golang_x_sys//unix",
    ],
)

go_binary(
    name = "wifid",
    embed = [":wifid_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "wifid_riscv64",
    embed = [":wifid_lib"],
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
    name = "wifid_test",
    size = "small",
    srcs = [
        "adapters_sharing_test.go",
        "boot_test.go",
        "hotspot_test.go",
        "service_test.go",
        "station_test.go",
        "utils_test.go",
    ],
    embed = [":wifid_lib"],
    deps = [
        "//userland/quokkaos/internal/aicboot",
        "//userland/quokkaos/internal/aicfmac",
        "//userland/quokkaos/internal/wpa",
    ],
)
