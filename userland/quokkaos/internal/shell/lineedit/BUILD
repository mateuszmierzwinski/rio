load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The interactive shell's line editor: raw-mode keys, history, completion.
go_library(
    name = "lineedit",
    srcs = [
        "complete.go",
        "editor.go",
        "errors.go",
        "handlers.go",
        "interfaces.go",
        "keys.go",
        "models.go",
        "output.go",
        "state.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/shell/lineedit",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "lineedit_test",
    size = "small",
    srcs = [
        "editor_test.go",
        "utils_test.go",
    ],
    embed = [":lineedit"],
)
