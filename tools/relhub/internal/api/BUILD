load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The hub's controller (Rule 1.1.1): the release page, the index, downloads
# and the publish form, glued to net/http. The pages are embedded.
go_library(
    name = "api",
    srcs = [
        "controller.go",
        "errors.go",
        "gate.go",
        "handlers.go",
        "interfaces.go",
        "models.go",
        "output.go",
        "publish.go",
        "server.go",
        "utils.go",
    ],
    embedsrcs = glob(["web/*"]),
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/api",
    visibility = ["//tools/relhub:__subpackages__"],
    deps = [
        "//tools/relhub/internal/hub",
        "//tools/relhub/internal/keys",
        "//tools/relhub/internal/manifest",
        "//tools/relhub/internal/proto",
        "//tools/relhub/internal/trust",
    ],
)

go_test(
    name = "api_test",
    size = "small",
    srcs = [
        "controller_test.go",
        "fake_test.go",
        "gate_test.go",
        "handlers_test.go",
        "publish_test.go",
        "server_test.go",
        "utils_test.go",
    ],
    embed = [":api"],
    deps = [
        "//tools/relhub/internal/hub",
        "//tools/relhub/internal/keys",
        "//tools/relhub/internal/manifest",
        "//tools/relhub/internal/proto",
        "//tools/relhub/internal/trust",
    ],
)
