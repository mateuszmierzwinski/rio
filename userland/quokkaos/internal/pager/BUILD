load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# pager: QuokkaOS's less and more, written here.
go_library(
    name = "pager",
    srcs = [
        "document.go",
        "handlers.go",
        "interfaces.go",
        "keys.go",
        "models.go",
        "more.go",
        "output.go",
        "prompt.go",
        "utils.go",
        "viewer.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/pager",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["//userland/quokkaos/internal/termtext"],
)

go_test(
    name = "pager_test",
    size = "small",
    srcs = [
        "cve_test.go",
        "document_test.go",
        "fakes_test.go",
        "keys_test.go",
        "more_test.go",
        "utils_test.go",
        "viewer_test.go",
    ],
    embed = [":pager"],
)
