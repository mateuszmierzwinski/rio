# boardfs: a file service for the VisionFive 2, and a client for this
# workstation. **Not part of the kernel** — an ordinary static Go binary that
# the kernel loads like any other program, kept here rather than under
# kernel so that nothing can mistake it for one.
load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

go_library(
    name = "proto",
    srcs = ["internal/proto/proto.go"],
    importpath = "mattmierzwinski.com/rio/tools/boardfs/internal/proto",
    visibility = ["//visibility:private"],
)

go_library(
    name = "service",
    srcs = [
        "internal/service/interfaces.go",
        "internal/service/service.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/boardfs/internal/service",
    visibility = ["//visibility:private"],
    deps = [":proto"],
)

go_library(
    name = "fsadapter",
    srcs = ["internal/fsadapter/fsadapter.go"],
    importpath = "mattmierzwinski.com/rio/tools/boardfs/internal/fsadapter",
    visibility = ["//visibility:private"],
    deps = [":service"],
)

go_library(
    name = "boardfsd_lib",
    srcs = ["cmd/boardfsd/main.go"],
    importpath = "mattmierzwinski.com/rio/tools/boardfs/cmd/boardfsd",
    visibility = ["//visibility:private"],
    deps = [
        ":fsadapter",
        ":service",
    ],
)

# The board binary. Built for linux/riscv64 and statically linked, because it
# runs on a kernel with no dynamic loader and no libc.
go_binary(
    name = "boardfsd",
    embed = [":boardfsd_lib"],
    goarch = "riscv64",
    goos = "linux",
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

go_library(
    name = "boardfs_lib",
    srcs = ["cmd/boardfs/main.go"],
    importpath = "mattmierzwinski.com/rio/tools/boardfs/cmd/boardfs",
    visibility = ["//visibility:private"],
    deps = [":proto"],
)

# The client, for this workstation's own architecture.
go_binary(
    name = "boardfs",
    embed = [":boardfs_lib"],
    visibility = ["//visibility:public"],
)

go_test(
    name = "proto_test",
    size = "small",
    srcs = ["internal/proto/proto_test.go"],
    embed = [":proto"],
)

go_test(
    name = "service_test",
    size = "small",
    srcs = ["internal/service/service_test.go"],
    embed = [":service"],
    deps = [":proto"],
)

go_test(
    name = "fsadapter_test",
    size = "small",
    srcs = ["internal/fsadapter/fsadapter_test.go"],
    embed = [":fsadapter"],
    deps = [":service"],
)

exports_files(["go.mod"])
