load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# An AICSemi AIC8800 Wi-Fi adapter that waits for its firmware: the boot
# ROM's messages, the maker's files cut into them, and the upload (plan
# K10.6). The firmware is fetched to the board, never part of the repository.
go_library(
    name = "aicboot",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
        "uploader.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/aicboot",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "aicboot_test",
    size = "small",
    srcs = [
        "uploader_test.go",
        "utils_test.go",
    ],
    embed = [":aicboot"],
)
