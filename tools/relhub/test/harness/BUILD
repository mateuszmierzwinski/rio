load("@io_bazel_rules_go//go:def.bzl", "go_library")

# The whole product on one machine, for the black-box suites: a real hub
# (controller, core, disk store in a temporary directory) behind a real
# socket, the publisher's real core, and a board's real client installing
# into temporary directories. Nothing is mocked but the network's distance.
go_library(
    name = "harness",
    testonly = True,
    srcs = [
        "hostile.go",
        "world.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/test/harness",
    visibility = ["//tools/relhub/test:__subpackages__"],
    deps = [
        "//tools/relhub/internal/adapters/diskstore",
        "//tools/relhub/internal/adapters/hubhttp",
        "//tools/relhub/internal/adapters/installfs",
        "//tools/relhub/internal/adapters/keydir",
        "//tools/relhub/internal/adapters/localfiles",
        "//tools/relhub/internal/adapters/sysclock",
        "//tools/relhub/internal/api",
        "//tools/relhub/internal/client",
        "//tools/relhub/internal/hub",
        "//tools/relhub/internal/keys",
        "//tools/relhub/internal/manifest",
        "//tools/relhub/internal/proto",
        "//tools/relhub/internal/publisher",
    ],
)
