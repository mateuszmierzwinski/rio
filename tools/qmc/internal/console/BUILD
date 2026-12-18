load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The console's core, drawn with the monorepo's shared text-mode widgets
# (//lib/go/termkit) — the same ones Lazurite is built from, which is
# what makes QMC look like it. It knows the Terminal and Board ports and
# nothing about HTTP.
go_library(
    name = "console",
    srcs = [
        "app.go",
        "commands.go",
        "draw.go",
        "interfaces.go",
        "models.go",
        "output.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/qmc/internal/console",
    visibility = ["//tools/qmc:__subpackages__"],
    deps = [
        "//lib/go/termkit/term",
        "//lib/go/termkit/ui",
        "//tools/qmc/internal/proto",
    ],
)

go_test(
    name = "console_test",
    size = "small",
    srcs = [
        "app_test.go",
        "processes_test.go",
        "utils_test.go",
    ],
    embed = [":console"],
    deps = [
        "//lib/go/termkit/term",
        "//lib/go/termkit/ui",
        "//tools/qmc/internal/proto",
    ],
)
