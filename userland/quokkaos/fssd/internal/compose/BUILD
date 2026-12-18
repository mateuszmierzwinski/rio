load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])

go_library(
    name = "compose",
    srcs = [
        "compose.go",
        "errors.go",
        "interfaces.go",
        "lifecycle.go",
        "models.go",
        "server.go",
        "trees.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/compose",
    deps = [
        "//lib/go/sealed",
        "//userland/quokkaos/fssd/internal/adapters/keyfile",
        "//userland/quokkaos/fssd/internal/adapters/localfs",
        "//userland/quokkaos/fssd/internal/adapters/passwords",
        "//userland/quokkaos/fssd/internal/adapters/reserved",
        "//userland/quokkaos/fssd/internal/adapters/store",
        "//userland/quokkaos/fssd/internal/api",
        "//userland/quokkaos/fssd/internal/core/accounts",
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/authn",
        "//userland/quokkaos/fssd/internal/core/config",
        "//userland/quokkaos/fssd/internal/core/drives",
        "//userland/quokkaos/fssd/internal/core/files",
        "//userland/quokkaos/fssd/internal/core/fsys",
        "//userland/quokkaos/fssd/internal/core/janitor",
        "//userland/quokkaos/fssd/internal/core/protocols",
        "//userland/quokkaos/fssd/internal/core/sessions",
        "//userland/quokkaos/fssd/internal/core/sharecfg",
        "//userland/quokkaos/fssd/internal/core/shares",
        "//userland/quokkaos/fssd/internal/core/supervisor",
        "//userland/quokkaos/fssd/internal/core/uploads",
    ],
)

go_test(
    name = "compose_test",
    srcs = ["compose_test.go"],
    embed = [":compose"],
    deps = [
        "//userland/quokkaos/fssd/internal/core/auth",
        "//userland/quokkaos/fssd/internal/core/drives",
        "//userland/quokkaos/fssd/internal/core/shares",
        "//userland/quokkaos/fssd/internal/core/supervisor",
        "//userland/quokkaos/fssd/web",
    ],
)
