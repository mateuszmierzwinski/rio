load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The hub's business logic: what may be published and what is served. It
# knows nothing of HTTP or of the disk (Rule 1.4).
go_library(
    name = "hub",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
        "service.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/hub",
    visibility = ["//tools/relhub:__subpackages__"],
    deps = [
        "//tools/relhub/internal/keys",
        "//tools/relhub/internal/manifest",
        "//tools/relhub/internal/proto",
        "//tools/relhub/internal/trust",
    ],
)

go_test(
    name = "hub_test",
    size = "small",
    srcs = [
        "service_test.go",
        "utils_test.go",
    ],
    embed = [":hub"],
    deps = [
        "//tools/relhub/internal/keys",
        "//tools/relhub/internal/manifest",
        "//tools/relhub/internal/proto",
        "//tools/relhub/internal/trust",
    ],
)
