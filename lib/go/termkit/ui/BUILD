load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "ui",
    srcs = [
        "chrome.go",
        "dialogs.go",
        "editorview.go",
        "interfaces.go",
        "keys.go",
        "menu.go",
        "models.go",
        "widgets.go",
    ],
    importpath = "mattmierzwinski.com/rio/lib/go/termkit/ui",
    visibility = ["//visibility:public"],
    deps = [
        "//lib/go/termkit/edit",
        "//lib/go/termkit/term",
        "//lib/go/langkit/lexer",
    ],
)

go_test(
    name = "ui_test",
    srcs = ["ui_test.go"],
    embed = [":ui"],
    deps = [
        "//lib/go/termkit/edit",
        "//lib/go/termkit/term",
        "//lib/go/langkit/lexer",
    ],
)
