load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# fileops: the commands that change files (cp, mv, rm, mkdir, rmdir, touch,
# chmod, chown, chgrp, ln, link, unlink, install, dd, sync), GNU style.
go_library(
    name = "fileops",
    srcs = [
        "chmod.go",
        "chown.go",
        "copy.go",
        "cp.go",
        "dd.go",
        "dd_operands.go",
        "dirs.go",
        "errors.go",
        "install.go",
        "interfaces.go",
        "link.go",
        "ln.go",
        "models.go",
        "mv.go",
        "output.go",
        "paths.go",
        "rm.go",
        "sync.go",
        "targets.go",
        "tools.go",
        "touch.go",
        "utils.go",
        "walk.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/fileops",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/coreutils",
        "//userland/quokkaos/internal/getopt",
    ],
)

go_test(
    name = "fileops_test",
    size = "small",
    srcs = glob(["*_test.go"]),
    embed = [":fileops"],
    deps = [
        "//userland/quokkaos/internal/coreutils",
        "//userland/quokkaos/internal/coreutils/coretest",
    ],
)
