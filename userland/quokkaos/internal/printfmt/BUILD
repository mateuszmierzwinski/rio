load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# printfmt: printf's FORMAT expansion and echo -e's escapes, shared by the
# shell's printf/echo builtins and coreutils' printf/echo.
go_library(
    name = "printfmt",
    srcs = [
        "echo.go",
        "escapes.go",
        "interfaces.go",
        "models.go",
        "printfmt.go",
        "utils.go",
        "verbs.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/printfmt",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "printfmt_test",
    size = "small",
    srcs = [
        "echo_test.go",
        "escapes_test.go",
        "printfmt_test.go",
        "utils_test.go",
    ],
    embed = [":printfmt"],
)
