load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# fileinfo: the commands that look at files and paths without changing
# them — ls, stat, du, df, readlink, realpath, basename, dirname, mktemp
# and pwd — as GNU coreutils has them.
go_library(
    name = "fileinfo",
    srcs = [
        "df.go",
        "du.go",
        "errors.go",
        "flags.go",
        "interfaces.go",
        "ls.go",
        "ls_run.go",
        "ls_sort.go",
        "ls_write.go",
        "mktemp.go",
        "models.go",
        "mounts.go",
        "names.go",
        "output.go",
        "pwd.go",
        "readlink.go",
        "realpath.go",
        "resolve.go",
        "stat.go",
        "stat_facts.go",
        "tools.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/fileinfo",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/coreutils",
        "//userland/quokkaos/internal/getopt",
    ],
)

go_test(
    name = "fileinfo_test",
    size = "small",
    srcs = [
        "cve_test.go",
        "df_test.go",
        "du_test.go",
        "helpers_test.go",
        "ls_test.go",
        "mktemp_test.go",
        "paths_test.go",
        "stat_test.go",
        "utils_test.go",
    ],
    embed = [":fileinfo"],
    deps = [
        "//userland/quokkaos/internal/coreutils",
        "//userland/quokkaos/internal/coreutils/coretest",
    ],
)
