"""GLSL -> SPIR-V -> a C header, as a build step (plan A7.2).

`glslc` (shaderc, built on glslang) compiles a shader for Vulkan 1.1 on the
host; the SPIR-V words are written into a header as a `uint32_t` array with
its size, so a test program embeds its shaders and needs no files at run time.
glslc is a host tool, like the kernel's clang (ORG.md §7): both build machines
have shaderc v2026.1. A missing glslc fails the build loudly.
"""

def _embed_command(stage, symbol):
    # od prints the module as host-order 32-bit words; SPIR-V is a stream of
    # little-endian words and both build hosts are x86-64, so they agree. The
    # header is regenerated from the .glsl on every change of it.
    return " && ".join([
        "glslc -fshader-stage=%s --target-env=vulkan1.1 -O -o $(@D)/%s.spv $<" % (stage, symbol),
        "od -An -v -tx4 $(@D)/%s.spv | awk -v sym=%s -f $(location //tests/gpu/shaders:embed.awk) > $@" % (symbol, symbol),
    ])

def spirv_header(name, src, stage, symbol = None):
    """Compiles src (a GLSL shader of the given stage: comp, vert, frag) and
    emits `<name>.h` declaring `<symbol>_spv[]` and `<symbol>_spv_size`
    (bytes). symbol defaults to name."""
    symbol = symbol or name
    native.genrule(
        name = name,
        srcs = [src],
        outs = [name + ".h"],
        cmd = _embed_command(stage, symbol),
        tools = ["//tests/gpu/shaders:embed.awk"],
        visibility = ["//tests/gpu:__subpackages__"],
    )
