load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# bluetoothd: the board's Bluetooth controller made ready (a Realtek one's
# patch loaded) and kept: the beginning of RIO's own Bluetooth stack (plan
# K10.5). A QuokkaOS service.
go_library(
    name = "bluetoothd_lib",
    srcs = [
        "adapters.go",
        "controller.go",
        "errors.go",
        "interfaces.go",
        "link.go",
        "listener.go",
        "main.go",
        "models.go",
        "mouse.go",
        "pair.go",
        "service.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/bluetoothd",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/inputarea",
        "//userland/quokkaos/internal/att",
        "//userland/quokkaos/internal/btbond",
        "//userland/quokkaos/internal/btstate",
        "//userland/quokkaos/internal/hci",
        "//userland/quokkaos/internal/hidmap",
        "//userland/quokkaos/internal/l2cap",
        "//userland/quokkaos/internal/rtlbt",
        "//userland/quokkaos/internal/smp",
        "@org_golang_x_sys//unix",
    ],
)

go_binary(
    name = "bluetoothd",
    embed = [":bluetoothd_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "bluetoothd_riscv64",
    embed = [":bluetoothd_lib"],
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
    name = "bluetoothd_test",
    size = "small",
    srcs = [
        "adapters_test.go",
        "controller_test.go",
        "link_test.go",
        "mouse_test.go",
        "pair_test.go",
        "service_test.go",
        "utils_test.go",
    ],
    embed = [":bluetoothd_lib"],
    deps = [
        "//userland/quokkaos/internal/adapters/inputarea",
        "//userland/quokkaos/internal/att",
        "//userland/quokkaos/internal/btbond",
        "//userland/quokkaos/internal/btstate",
        "//userland/quokkaos/internal/hci",
        "//userland/quokkaos/internal/l2cap",
        "//userland/quokkaos/internal/rtlbt",
        "//userland/quokkaos/internal/smp",
        "@org_golang_x_sys//unix",
    ],
)
