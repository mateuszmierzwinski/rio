load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# ptp: the Picture Transfer Protocol and MTP, as far as reading a phone's or
# a camera's files needs (plan K10.4). Pure: the bytes travel through a
# Transport the caller gives.
go_library(
    name = "ptp",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
        "session.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/ptp",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "ptp_test",
    size = "small",
    srcs = [
        "cve_test.go",
        "fake_test.go",
        "session_test.go",
    ],
    embed = [":ptp"],
)
