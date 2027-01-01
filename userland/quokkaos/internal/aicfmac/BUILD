load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# An AICSemi AIC8800 Wi-Fi adapter whose firmware runs: the messages that
# bring it up as a station and make it scan (plan K10.6). Pure.
go_library(
    name = "aicfmac",
    srcs = [
        "ap.go",
        "apframes.go",
        "bringup.go",
        "errors.go",
        "join.go",
        "models.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/aicfmac",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "aicfmac_test",
    size = "small",
    srcs = [
        "ap_test.go",
        "bringup_test.go",
        "join_test.go",
        "utils_test.go",
    ],
    embed = [":aicfmac"],
)
