load("@rules_cc//cc:defs.bzl", "cc_binary")

# weston's simple-shm (MIT), unmodified (plan E4.8): PROVENANCE.md. A Wayland
# test client: an xdg toplevel drawn from shm buffers, Escape quits.

package(default_visibility = ["//visibility:public"])

licenses(["notice"])

exports_files(["COPYING"])

cc_binary(
    name = "simple-shm",
    srcs = [
        "clients/simple-shm.c",
        "config.h",
        "include/libweston/zalloc.h",
        "shared/os-compatibility.c",
        "shared/os-compatibility.h",
    ],
    copts = [
        "-std=gnu11",
        "-Ithird_party/c/weston_clients",
        "-Ithird_party/c/weston_clients/include",
        "-Wno-unused-parameter",
    ],
    linkstatic = True,
    deps = [
        "//third_party/c/wayland:client",
        "//third_party/c/wayland:xdg_shell",
    ],
)
