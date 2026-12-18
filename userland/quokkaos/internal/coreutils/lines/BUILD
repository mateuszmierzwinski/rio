load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# lines: cat, tac, head, tail, wc, nl, tee, rev, fold, expand, unexpand, yes, seq.
go_library(
    name = "lines",
    srcs = [
        "cat.go",
        "count_flags.go",
        "errors.go",
        "expand.go",
        "flags.go",
        "fold.go",
        "head.go",
        "interfaces.go",
        "models.go",
        "nl.go",
        "output.go",
        "rev.go",
        "seq.go",
        "session.go",
        "stream.go",
        "tac.go",
        "tail.go",
        "tee.go",
        "tools.go",
        "unexpand.go",
        "units.go",
        "utils.go",
        "wc.go",
        "yes.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/lines",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/coreutils",
        "//userland/quokkaos/internal/getopt",
        "//userland/quokkaos/internal/posixre",
    ],
)

go_test(
    name = "lines_test",
    size = "small",
    srcs = glob(["*_test.go"]),
    embed = [":lines"],
    deps = [
        "//userland/quokkaos/internal/coreutils",
        "//userland/quokkaos/internal/coreutils/coretest",
    ],
)
