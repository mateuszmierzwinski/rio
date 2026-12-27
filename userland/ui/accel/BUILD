load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")
load("//tests/gpu/shaders:spirv.bzl", "spirv_header")

# The accelerant (plan E2.15; Matt 2026-12-26: the whole desktop draws
# Direct2D-style on the hardware, the BeOS way). drawlist is what is asked to
# be drawn, pure and host-tested; the renderer puts a list on the GPU.
_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

cc_library(
    name = "drawlist",
    srcs = ["src/drawlist.c"],
    hdrs = ["src/drawlist.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    visibility = ["//userland/ui:__subpackages__"],
)

cc_test(
    name = "drawlist_test",
    size = "small",
    srcs = ["test/drawlist_test.c"],
    copts = _COPTS,
    deps = [":drawlist"],
)

# The one shader pair, GLSL here and SPIR-V embedded (the ladder's rule).
spirv_header(
    name = "accel_vert",
    src = "shaders/accel.vert",
    stage = "vert",
)

spirv_header(
    name = "accel_frag",
    src = "shaders/accel.frag",
    stage = "frag",
)

spirv_header(
    name = "accel_glass_frag",
    src = "shaders/accel_glass.frag",
    stage = "frag",
)

spirv_header(
    name = "accel_glass_solid_frag",
    src = "shaders/accel_glass_solid.frag",
    stage = "frag",
)

spirv_header(
    name = "accel_layer_frag",
    src = "shaders/accel_layer.frag",
    stage = "frag",
)

spirv_header(
    name = "accel_solid_frag",
    src = "shaders/accel_solid.frag",
    stage = "frag",
)

spirv_header(
    name = "accel_solid_picture_frag",
    src = "shaders/accel_solid_picture.frag",
    stage = "frag",
)

# The renderer: a list put on the GPU with Vulkan, on the ladder's harness
# (a loader opened at run time: nothing links libvulkan).
cc_library(
    name = "accel_vk",
    srcs = [
        "src/accel_vk.c",
        ":accel_frag",
        ":accel_glass_frag",
        ":accel_glass_solid_frag",
        ":accel_layer_frag",
        ":accel_solid_frag",
        ":accel_solid_picture_frag",
        ":accel_vert",
    ],
    hdrs = ["src/accel_vk.h"],
    copts = _COPTS + ["-Wno-unused-parameter"],
    strip_include_prefix = "src",
    visibility = ["//userland/ui:__subpackages__"],
    deps = [
        ":drawlist",
        "//tests/gpu/harness",
    ],
)

# What a desktop's frame costs through it (README.md).
cc_binary(
    name = "acceldemo",
    srcs = ["src/acceldemo_main.c"],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        ":accel_vk",
        ":drawlist",
    ],
)
