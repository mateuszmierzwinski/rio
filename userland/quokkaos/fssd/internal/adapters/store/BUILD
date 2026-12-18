load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "store",
    srcs = [
        "atomic.go",
        "errors.go",
        "journal.go",
        "store.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/store",
    deps = [
        "//userland/quokkaos/fssd/internal/core/config",
        "//userland/quokkaos/fssd/internal/core/uploads",
    ],
)

go_test(
    name = "store_test",
    srcs = [
        "journal_test.go",
        "store_test.go",
    ],
    embed = [":store"],
    deps = [
        "//userland/quokkaos/fssd/internal/core/config",
        "//userland/quokkaos/fssd/internal/core/uploads",
    ],
)
