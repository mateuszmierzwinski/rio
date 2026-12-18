load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# sftp: QuokkaOS's own SFTP server (protocol 3 with OpenSSH's posix-rename and
# fsync), run as the SSH server's sftp subsystem.
go_library(
    name = "sftp",
    srcs = [
        "dirs.go",
        "errors.go",
        "handlers.go",
        "interfaces.go",
        "models.go",
        "output.go",
        "server.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/sftp",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "sftp_test",
    srcs = ["sftp_test.go"],
    embed = [":sftp"],
)
