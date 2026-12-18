# netfs: a directory on this workstation, served to minikern over TCP so the
# board can run programs and init systems without rebuilding an image.
load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")
load("@io_bazel_rules_go//proto:def.bzl", "go_proto_library")
exports_files(["go.mod"])

load("@protobuf//bazel:proto_library.bzl", "proto_library")

proto_library(
    name = "netfs_proto",
    srcs = ["proto/netfs.proto"],
    visibility = ["//visibility:private"],
)

go_proto_library(
    name = "netfspb",
    compilers = [
        "@io_bazel_rules_go//proto:go_proto",
        "@io_bazel_rules_go//proto:go_grpc_v2",
    ],
    importpath = "mattmierzwinski.com/rio/tools/netfs/proto/netfspb",
    proto = ":netfs_proto",
    visibility = ["//visibility:private"],
)

go_library(
    name = "proto",
    srcs = ["internal/proto/proto.go"],
    importpath = "mattmierzwinski.com/rio/tools/netfs/internal/proto",
    visibility = ["//visibility:private"],
    deps = [
        ":netfspb",
        "@org_golang_google_protobuf//proto",
    ],
)

go_library(
    name = "service",
    srcs = [
        "internal/service/interfaces.go",
        "internal/service/models.go",
        "internal/service/service.go",
        "internal/service/utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/netfs/internal/service",
    visibility = ["//visibility:private"],
    deps = [":netfspb"],
)

go_library(
    name = "fsadapter",
    srcs = ["internal/fsadapter/fsadapter.go"],
    importpath = "mattmierzwinski.com/rio/tools/netfs/internal/fsadapter",
    visibility = ["//visibility:private"],
)

go_library(
    name = "netfsd_lib",
    srcs = [
        "cmd/netfsd/guard.go",
        "cmd/netfsd/main.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/netfs/cmd/netfsd",
    visibility = ["//visibility:private"],
    deps = [
        ":fsadapter",
        ":netfspb",
        ":proto",
        ":service",
        "@org_golang_google_grpc//:grpc",
        "@org_golang_google_grpc//keepalive",
    ],
)

go_binary(
    name = "netfsd",
    embed = [":netfsd_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

go_test(
    name = "service_test",
    srcs = ["internal/service/service_test.go"],
    embed = [":service"],
    deps = [":netfspb"],
)

go_test(
    name = "fsadapter_test",
    srcs = ["internal/fsadapter/fsadapter_test.go"],
    embed = [":fsadapter"],
)

go_test(
    name = "netfsd_test",
    srcs = ["cmd/netfsd/guard_test.go"],
    embed = [":netfsd_lib"],
)
