load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The filesystem adapter: the only place in QuokkaOS that touches os for
# files, which is what makes the syscall gap report actionable — when
# something is missing there is one file to look in to see how the design
# works around it.
go_library(
    name = "osfs",
    srcs = [
        "errors.go",
        "osfs.go",
        "sftpfs.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/osfs",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/logfile",
        "//userland/quokkaos/internal/sftp",
    ],
)

go_test(
    name = "osfs_test",
    srcs = ["osfs_test.go"],
    embed = [":osfs"],
)
