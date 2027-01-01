load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# The station's side of the WPA2 key handshake with a pre-shared key, for
# CCMP: from IEEE 802.11 (plan K10.6). Pure.
go_library(
    name = "wpa",
    srcs = [
        "authenticator.go",
        "errors.go",
        "handshake.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/wpa",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "wpa_test",
    size = "small",
    srcs = [
        "authenticator_test.go",
        "wpa_test.go",
    ],
    embed = [":wpa"],
)
