load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# fields: sort, uniq, cut, paste, tr, comm, join, shuf and split, GNU
# coreutils style, for /bin/coreutils.
go_library(
    name = "fields",
    srcs = [
        "comm.go",
        "compare.go",
        "cut.go",
        "errors.go",
        "input.go",
        "interfaces.go",
        "join.go",
        "models.go",
        "options.go",
        "output.go",
        "paste.go",
        "shuf.go",
        "sort.go",
        "split.go",
        "tools.go",
        "tr.go",
        "trset.go",
        "uniq.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/fields",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/coreutils",
        "//userland/quokkaos/internal/getopt",
    ],
)

go_test(
    name = "fields_test",
    size = "small",
    srcs = [
        "comm_test.go",
        "cut_test.go",
        "cve_test.go",
        "join_test.go",
        "paste_test.go",
        "shuf_test.go",
        "sort_test.go",
        "split_test.go",
        "tools_test.go",
        "tr_test.go",
        "uniq_test.go",
        "utils_test.go",
    ],
    embed = [":fields"],
    deps = ["//userland/quokkaos/internal/coreutils/coretest"],
)
