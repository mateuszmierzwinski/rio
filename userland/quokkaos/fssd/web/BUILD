load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "web",
    srcs = ["embed.go"],
    embedsrcs = glob([
        "app.html",
        "login.html",
        "static/**",
    ]),
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/web",
)

go_test(
    name = "web_test",
    srcs = ["web_test.go"],
    embed = [":web"],
)
