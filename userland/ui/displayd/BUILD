load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# displayd — RIO's display server (plan E4.3, docs/gpu/desktop-plan.md). Its
# core (the scene) is tested on the host; the screen is /dev/fb0 on the board.

_COPTS = [
    "-std=gnu11",
    "-O2",
    "-Wall",
    "-Wextra",
    "-Werror",
]

cc_library(
    name = "core",
    srcs = [
        "src/beam.c",
        "src/btsheet.c",
        "src/chrome.c",
        "src/clients.c",
        "src/demo.c",
        "src/deskgrid.c",
        "src/desktop.c",
        "src/launch.c",
        "src/menu.c",
        "src/padwatch.c",
        "src/rects.c",
        "src/scene.c",
        "src/scene_list.c",
        "src/shotkeys.c",
        "src/sysmeter.c",
        "src/volsheet.c",
        "src/wifisheet.c",
        "src/wm.c",
    ],
    hdrs = [
        "src/beam.h",
        "src/btsheet.h",
        "src/chrome.h",
        "src/clients.h",
        "src/demo.h",
        "src/deskgrid.h",
        "src/desktop.h",
        "src/launch.h",
        "src/menu.h",
        "src/padwatch.h",
        "src/rects.h",
        "src/scene.h",
        "src/scene_list.h",
        "src/sysmeter.h",
        "src/shotkeys.h",
        "src/volsheet.h",
        "src/wifisheet.h",
        "src/wm.h",
    ],
    copts = _COPTS,
    linkopts = ["-lm"],
    strip_include_prefix = "src",
    deps = [
        "//userland/ui/accel:drawlist",
        "//userland/ui/accel:fromlist",
        "//userland/ui/apps/settings:wifistat",
        "//userland/ui/canvas",
        "//userland/ui/protocol",
        "//userland/ui/protocol:btstatus",
        "//userland/ui/protocol:desktop_settings",
        "//userland/ui/protocol:pads",
        "//userland/ui/protocol:shortcut",
    ],
)

cc_binary(
    name = "displayd",
    srcs = [
        "src/back_area.c",
        "src/back_area.h",
        "src/client_areas.c",
        "src/client_areas.h",
        "src/cursor.c",
        "src/cursor.h",
        "src/displayd_main.c",
        "src/flip.c",
        "src/flip.h",
        "src/gpu.c",
        "src/gpu.h",
        "src/hid_dev.c",
        "src/input.c",
        "src/screen.h",
        "src/screen_fb.c",
    ],
    copts = _COPTS,
    deps = [
        "//kernel:bootlogo",
        "//userland/ui/accel:accel_vk",
        "//userland/ui/apps/settings:mixer",
        ":core",
        ":hid",
        ":wayland",
    ],
)

# /dev/hid's records into the input handlers (plan E4.5): pure, host-tested.
cc_library(
    name = "hid",
    srcs = ["src/hid.c"],
    hdrs = [
        "src/hid.h",
        "src/input.h",
        "src/input_ring.h",
    ],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "beam_test",
    size = "small",
    srcs = ["test/beam_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":core",
    ],
)

cc_test(
    name = "deskgrid_test",
    size = "small",
    srcs = ["test/deskgrid_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":core",
    ],
)

cc_test(
    name = "hid_test",
    size = "small",
    srcs = ["test/hid_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":hid",
    ],
)

# The Wayland side (plan E4.8), on RIO's port of libwayland.
cc_library(
    name = "wayland",
    srcs = [
        "src/wl_data.c",
        "src/wl_decoration.c",
        "src/wl_keys.c",
        "src/wl_seat.c",
        "src/wl_server.c",
        "src/wl_shell.c",
        "src/wl_surface.c",
    ],
    hdrs = ["src/wl_server.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [
        "//third_party/c/wayland:server",
        "//third_party/c/wayland:xdg_decoration",
        "//third_party/c/wayland:xdg_shell",
        ":core",
    ],
)

cc_test(
    name = "wl_server_test",
    size = "small",
    srcs = ["test/wl_server_test.c"],
    copts = _COPTS,
    data = ["data/us.xkb"],
    linkopts = ["-lpthread"],
    linkstatic = True,
    deps = [
        "//third_party/c/wayland:client",
        ":check",
        ":wayland",
    ],
)

cc_test(
    name = "wl_decoration_test",
    size = "small",
    srcs = ["test/wl_decoration_test.c"],
    copts = _COPTS,
    data = ["data/us.xkb"],
    linkopts = ["-lpthread"],
    linkstatic = True,
    deps = [
        "//third_party/c/wayland:client",
        "//third_party/c/wayland:xdg_decoration",
        ":check",
        ":wayland",
    ],
)

cc_test(
    name = "wl_clients_test",
    size = "small",
    srcs = ["test/wl_clients_test.c"],
    args = [
        "$(rootpath //third_party/c/weston_clients:simple-shm)",
        "$(rootpath data/us.xkb)",
    ],
    copts = _COPTS,
    data = [
        "data/us.xkb",
        "//third_party/c/weston_clients:simple-shm",
    ],
    linkstatic = True,
    deps = [
        ":check",
        ":wayland",
    ],
)

cc_library(
    name = "check",
    hdrs = ["test/check.h"],
    strip_include_prefix = "test",
)

[cc_test(
    name = name,
    size = "small",
    srcs = ["test/%s.c" % name],
    copts = _COPTS,
    deps = [
        ":check",
        ":core",
    ],
) for name in [
    "rects_test",
    "scene_test",
    "scene_list_test",
    "clients_test",
    "wm_test",
    "sysmeter_test",
    "desktop_test",
    "menu_test",
    "padwatch_test",
    "volsheet_test",
    "shotkeys_test",
    "btsheet_test",
    "wifisheet_test",
]]
