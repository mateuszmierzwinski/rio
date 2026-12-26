load("@rules_cc//cc:defs.bzl", "cc_test")
load(":spirv.bzl", "spirv_header")

# The ladder's shaders (plan A7.2): GLSL here, SPIR-V embedded as headers.
exports_files(
    ["embed.awk"],
    visibility = ["//visibility:public"],
)

spirv_header(
    name = "double_comp",
    src = "double.comp",
    stage = "comp",
)

cc_test(
    name = "spirv_test",
    size = "small",
    srcs = [
        ":double_comp",
        "spirv_test.c",
    ],
)

spirv_header(
    name = "triangle_vert",
    src = "triangle.vert",
    stage = "vert",
)

spirv_header(
    name = "triangle_frag",
    src = "triangle.frag",
    stage = "frag",
)

spirv_header(
    name = "quad_vert",
    src = "quad.vert",
    stage = "vert",
)

spirv_header(
    name = "textured_frag",
    src = "textured.frag",
    stage = "frag",
)

spirv_header(
    name = "blur_comp",
    src = "blur.comp",
    stage = "comp",
)

spirv_header(
    name = "forever_comp",
    src = "forever.comp",
    stage = "comp",
)

# E2.2: T5's triangle turned by a push constant, for the display.
spirv_header(
    name = "turning_vert",
    src = "turning.vert",
    stage = "vert",
)
