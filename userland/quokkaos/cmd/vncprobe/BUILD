load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

# vncprobe: the host-side client the board suite judges vncd with.
go_library(
    name = "vncprobe_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/vncprobe",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/passfile",
        "//userland/quokkaos/internal/adapters/pngshot",
        "//userland/quokkaos/internal/rfb",
    ],
)

go_binary(
    name = "vncprobe",
    embed = [":vncprobe_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)
