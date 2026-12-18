load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# SNTP (RFC 4330), the client half: the request, and what a reply says the
# time is. Pure; cmd/timesyncd owns the socket and the clock.
go_library(
    name = "sntp",
    srcs = [
        "errors.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/sntp",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "sntp_test",
    size = "small",
    srcs = ["utils_test.go"],
    embed = [":sntp"],
)
