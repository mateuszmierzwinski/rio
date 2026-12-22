load("@rules_cc//cc:defs.bzl", "cc_library", "cc_test")

# libwayland 1.26.0 (MIT), ported to RIO (plan E4.8): PROVENANCE.md. Upstream's
# client, server and wire code, with only the transport changed
# (src/rio-transport.c: whole messages; on the host a SOCK_SEQPACKET socket,
# on the board kernel ports, X1.3). The protocol code is generated once by
# upstream's scanner and committed (regen_protocols.sh): the build runs no
# generator. Closures are invoked through libffi, the system's on the host.

package(default_visibility = ["//visibility:public"])

licenses(["notice"])

exports_files(["COPYING"])

_COPTS = [
    "-std=gnu11",
    "-fvisibility=hidden",
    "-Wno-unused-parameter",
    "-Wno-missing-field-initializers",
    "-Wno-sign-compare",
    "-Ithird_party/c/wayland",
]

_HDRS = [
    "src/wayland-util.h",
    "src/wayland-version.h",
]

cc_library(
    name = "wire",
    srcs = [
        "config.h",
        "generated/wayland-protocol.c",
        "src/connection.c",
        "src/rio-port.c",
        "src/rio-port.h",
        "src/rio-transport.c",
        "src/timespec-util.h",
        "src/wayland-os.c",
        "src/wayland-os.h",
        "src/wayland-private.h",
        "src/wayland-util.c",
    ],
    hdrs = _HDRS + ["src/rio-transport.h"],
    copts = _COPTS,
    includes = ["src"],
    linkopts = ["-lffi"],
)

cc_library(
    name = "client",
    srcs = [
        "src/wayland-client.c",
        "src/wayland-private.h",
    ],
    hdrs = [
        "generated/wayland-client-protocol.h",
        "generated/xdg-decoration-unstable-v1-client-protocol.h",
        "generated/xdg-shell-client-protocol.h",
        "src/wayland-client.h",
        "src/wayland-client-core.h",
    ],
    copts = _COPTS,
    includes = [
        "generated",
        "src",
    ],
    linkopts = ["-lpthread"],
    deps = [":wire"],
)

cc_library(
    name = "server",
    srcs = [
        "src/event-loop.c",
        "src/wayland-private.h",
        "src/wayland-server-private.h",
        "src/wayland-server.c",
        "src/wayland-shm.c",
    ],
    hdrs = [
        "generated/wayland-server-protocol.h",
        "generated/xdg-decoration-unstable-v1-server-protocol.h",
        "generated/xdg-shell-server-protocol.h",
        "src/rio-wayland-server.h",
        "src/wayland-server.h",
        "src/wayland-server-core.h",
    ],
    copts = _COPTS,
    includes = [
        "generated",
        "src",
    ],
    deps = [":wire"],
)

# xdg-shell's interfaces, for a program (or displayd) that speaks it: each
# links its own copy, as upstream programs generate theirs.
cc_library(
    name = "xdg_shell",
    srcs = ["generated/xdg-shell-protocol.c"],
    copts = _COPTS,
    deps = [":wire"],
)

# xdg-decoration (wayland-protocols, MIT): whether a toplevel draws its own
# title bar (displayd draws no tab for one that does; plan E4.3, Matt's
# decision of 2026-12-22). Its interfaces name xdg_toplevel's.
cc_library(
    name = "xdg_decoration",
    srcs = ["generated/xdg-decoration-unstable-v1-protocol.c"],
    copts = _COPTS,
    deps = [
        ":wire",
        ":xdg_shell",
    ],
)

cc_test(
    name = "transport_test",
    size = "small",
    srcs = ["test/transport_test.c"],
    copts = ["-std=gnu11"],
    linkopts = ["-lpthread"],
    linkstatic = True,
    deps = [
        ":client",
        ":server",
    ],
)
