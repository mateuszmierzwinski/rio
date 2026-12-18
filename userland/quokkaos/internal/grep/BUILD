load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# grep: grep, egrep and fgrep, GNU style, for /bin/coreutils.
go_library(
    name = "grep",
    srcs = [
        "errors.go",
        "flags.go",
        "grep.go",
        "interfaces.go",
        "matcher.go",
        "models.go",
        "options.go",
        "output.go",
        "scan.go",
        "utils.go",
        "walk.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/grep",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/coreutils",
        "//userland/quokkaos/internal/getopt",
        "//userland/quokkaos/internal/posixre",
    ],
)

go_test(
    name = "grep_test",
    size = "small",
    srcs = [
        "cve_test.go",
        "grep_test.go",
        "matcher_test.go",
        "utils_test.go",
    ],
    embed = [":grep"],
    deps = [
        "//userland/quokkaos/internal/coreutils",
        "//userland/quokkaos/internal/coreutils/coretest",
    ],
)
