load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# rio-get's business logic: what the board installs, and why it refuses.
# It knows nothing of HTTP or of the disk (Rule 1.4).
go_library(
    name = "client",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
        "output.go",
        "service.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/internal/client",
    visibility = ["//tools/relhub:__subpackages__"],
    deps = [
        "//tools/relhub/internal/keys",
        "//tools/relhub/internal/manifest",
        "//tools/relhub/internal/proto",
        "//tools/relhub/internal/trust",
    ],
)

go_test(
    name = "client_test",
    size = "small",
    srcs = [
        "fake_test.go",
        "output_test.go",
        "service_test.go",
        "utils_test.go",
    ],
    embed = [":client"],
    deps = [
        "//tools/relhub/internal/keys",
        "//tools/relhub/internal/manifest",
        "//tools/relhub/internal/proto",
        "//tools/relhub/internal/trust",
    ],
)
