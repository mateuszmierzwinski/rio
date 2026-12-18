load("@io_bazel_rules_go//go:def.bzl", "go_test")

# The board's real service scripts booted on the host (OpenRC port, O6).
go_test(
    name = "e2e_test",
    size = "small",
    srcs = ["board_test.go"],
    data = ["//userland/rootfs:etc"],
    deps = [
        "//userland/quokkaos/internal/adapters/osfs",
        "//userland/quokkaos/internal/adapters/rclinks",
        "//userland/quokkaos/internal/adapters/rcstate",
        "//userland/quokkaos/internal/adapters/shellos",
        "//userland/quokkaos/internal/deptree",
        "//userland/quokkaos/internal/graph",
        "//userland/quokkaos/internal/openrc",
        "//userland/quokkaos/internal/runlevel",
        "//userland/quokkaos/internal/shell/port",
    ],
)
