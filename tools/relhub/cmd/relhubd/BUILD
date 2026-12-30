load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# The composition root of the hub (Rule 7.3): flags, the token from the
# environment, the real disk, the real clock, the socket.
go_library(
    name = "relhubd_lib",
    srcs = [
        "errors.go",
        "interfaces.go",
        "main.go",
        "models.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/cmd/relhubd",
    visibility = ["//visibility:private"],
    deps = [
        "//tools/relhub/internal/adapters/diskstore",
        "//tools/relhub/internal/adapters/keydir",
        "//tools/relhub/internal/adapters/sysclock",
        "//tools/relhub/internal/api",
        "//tools/relhub/internal/hub",
        "//tools/relhub/internal/keys",
        "//tools/relhub/internal/version",
    ],
)

# The hub, for the machine that serves it. Pure and static: one file to copy.
go_binary(
    name = "relhubd",
    embed = [":relhubd_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

go_test(
    name = "relhubd_test",
    size = "small",
    srcs = ["main_test.go"],
    embed = [":relhubd_lib"],
    deps = [
        "//tools/relhub/internal/api",
        "//tools/relhub/internal/proto",
    ],
)
