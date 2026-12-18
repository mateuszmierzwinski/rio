load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "ftp",
    srcs = [
        "commands.go",
        "data.go",
        "errors.go",
        "handler_data.go",
        "handler_files.go",
        "handler_list.go",
        "handler_nav.go",
        "handler_session.go",
        "handler_transfer.go",
        "interfaces.go",
        "limiter.go",
        "linereader.go",
        "models.go",
        "output.go",
        "server.go",
        "session.go",
        "transfer.go",
        "utils.go",
        "vfs.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/proto/ftp",
    deps = [
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)

go_test(
    name = "ftp_test",
    size = "small",
    srcs = [
        "cve_test.go",
        "handler_data_test.go",
        "handler_files_test.go",
        "handler_list_test.go",
        "handler_nav_test.go",
        "handler_session_test.go",
        "handler_transfer_test.go",
        "harness_test.go",
        "limiter_test.go",
        "linereader_test.go",
        "output_test.go",
        "server_test.go",
        "session_test.go",
        "utils_test.go",
    ],
    embed = [":ftp"],
    deps = [
        "//userland/quokkaos/fssd/internal/adapters/localfs",
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/shares",
    ],
)
