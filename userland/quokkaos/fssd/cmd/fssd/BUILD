load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")
load("//:version.bzl", "RIO_VERSION")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

# fssd: the QuokkaOS file storage server.
go_library(
    name = "fssd_lib",
    srcs = [
        "launchers.go",
        "main.go",
        "version.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/cmd/fssd",
    visibility = ["//visibility:private"],
    x_defs = {
        "versionSeries": RIO_VERSION,
        "versionBuild": "{BUILD_TIMESTAMP}",
    },
    deps = [
        "//userland/quokkaos/fssd/internal/adapters/volumes",
        "//userland/quokkaos/fssd/internal/compose",
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/config",
        "//userland/quokkaos/fssd/internal/core/drives",
        "//userland/quokkaos/fssd/internal/core/shares",
        "//userland/quokkaos/fssd/internal/core/supervisor",
        "//userland/quokkaos/fssd/internal/proto/ftp",
        "//userland/quokkaos/fssd/internal/proto/s3",
        "//userland/quokkaos/fssd/internal/proto/tftp",
        "//userland/quokkaos/fssd/internal/proto/webdav",
        "//userland/quokkaos/fssd/web",
    ],
)

go_binary(
    name = "fssd",
    embed = [":fssd_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "fssd_riscv64",
    embed = [":fssd_lib"],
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
    name = "fssd_test",
    srcs = ["version_test.go"],
    embed = [":fssd_lib"],
)
