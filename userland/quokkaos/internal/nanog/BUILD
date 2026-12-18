load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# nanog: QuokkaOS's text editor, nano-style, written here.
go_library(
    name = "nanog",
    srcs = [
        "buffer.go",
        "commands.go",
        "editor.go",
        "handlers.go",
        "interfaces.go",
        "keys.go",
        "models.go",
        "output.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/nanog",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["//userland/quokkaos/internal/termtext"],
)

go_test(
    name = "nanog_test",
    size = "small",
    srcs = [
        "buffer_test.go",
        "editor_test.go",
        "utils_test.go",
    ],
    embed = [":nanog"],
)
