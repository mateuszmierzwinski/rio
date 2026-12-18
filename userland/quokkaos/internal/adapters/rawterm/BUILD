load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# rawterm: the raw terminal nanog, less and more draw on.
go_library(
    name = "rawterm",
    srcs = [
        "interfaces.go",
        "models.go",
        "rawterm.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rawterm",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = ["@org_golang_x_sys//unix"],
)

go_test(
    name = "rawterm_test",
    size = "small",
    srcs = ["rawterm_test.go"],
    embed = [":rawterm"],
    deps = ["@org_golang_x_sys//unix"],
)
