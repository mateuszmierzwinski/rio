load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# sed: a GNU-compatible stream editor. The parser (parse*.go) and the
# executor (exec*.go, match.go) are separate; regexes go through posixre.
go_library(
    name = "sed",
    srcs = [
        "errors.go",
        "exec.go",
        "exec_cmds.go",
        "inplace.go",
        "input.go",
        "interfaces.go",
        "match.go",
        "models.go",
        "output.go",
        "parse.go",
        "parse_addr.go",
        "parse_cmds.go",
        "parse_subst.go",
        "sed.go",
        "tools.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/sed",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/coreutils",
        "//userland/quokkaos/internal/getopt",
        "//userland/quokkaos/internal/posixre",
    ],
)

go_test(
    name = "sed_test",
    size = "small",
    srcs = [
        "cve_test.go",
        "errors_test.go",
        "files_test.go",
        "sed_test.go",
        "utils_test.go",
    ],
    embed = [":sed"],
    deps = ["//userland/quokkaos/internal/coreutils/coretest"],
)
