"""The riscv64-linux-musl GCC toolchain as a Bazel repository (plan B1.2).

tools/toolchain/build_musl_cross.sh builds the toolchain into
.cache/toolchains/riscv64-linux-musl (gitignored, per machine). This rule finds
it -- $RIO_MUSL_TOOLCHAIN, else that directory in the workspace -- links it
into the repository, asks the compiler for its built-in include directories,
and writes a cc_toolchain over it with rules_cc's standard Unix configuration
(so PIC, shared libraries and the opt/dbg modes behave as on any Linux).

Without a built toolchain the repository still analyses: its toolchain is
then a stub whose tools print the remedy and fail, so a checkout that never
builds for the board is not broken by it.
"""

_TRIPLE = "riscv64-linux-musl"

_BUILD = """
load("@rules_cc//cc:defs.bzl", "cc_toolchain")
load("@rules_cc//cc/private/toolchain:unix_cc_toolchain_config.bzl", "cc_toolchain_config")

package(default_visibility = ["//visibility:public"])

filegroup(name = "all_files", srcs = glob(["tc/**"], allow_empty = True))

cc_toolchain_config(
    name = "config",
    cpu = "riscv64",
    compiler = "gcc",
    toolchain_identifier = "rio-riscv64-linux-musl",
    host_system_name = "x86_64-unknown-linux-gnu",
    target_system_name = "{triple}",
    target_libc = "musl",
    abi_version = "lp64d",
    abi_libc_version = "musl-1.2.6",
    tool_paths = {tools},
    cxx_builtin_include_directories = {includes},
    compile_flags = ["-mcpu=sifive-u74", "-fstack-protector-strong", "-Wall", "-fno-omit-frame-pointer"],
    opt_compile_flags = ["-O2", "-DNDEBUG", "-ffunction-sections", "-fdata-sections"],
    dbg_compile_flags = ["-g"],
    cxx_flags = ["-std=c++17"],
    link_flags = ["-Wl,-z,relro,-z,now", "-Wl,--as-needed"],
    opt_link_flags = ["-Wl,--gc-sections"],
    link_libs = ["-lstdc++", "-lm"],
    unfiltered_compile_flags = ["-no-canonical-prefixes", "-Wno-builtin-macro-redefined",
        "-D__DATE__=\\"redacted\\"", "-D__TIMESTAMP__=\\"redacted\\"", "-D__TIME__=\\"redacted\\""],
    supports_start_end_lib = False,
)

cc_toolchain(
    name = "cc_toolchain",
    all_files = ":all_files",
    ar_files = ":all_files",
    as_files = ":all_files",
    compiler_files = ":all_files",
    dwp_files = ":all_files",
    linker_files = ":all_files",
    objcopy_files = ":all_files",
    strip_files = ":all_files",
    supports_param_files = 1,
    toolchain_config = ":config",
)

toolchain(
    name = "toolchain",
    exec_compatible_with = ["@platforms//os:linux", "@platforms//cpu:x86_64"],
    target_compatible_with = ["@platforms//os:linux", "@platforms//cpu:riscv64", "@@//platforms:musl"],
    toolchain = ":cc_toolchain",
    toolchain_type = "@bazel_tools//tools/cpp:toolchain_type",
)
"""

_TOOLS = ["ar", "cpp", "gcc", "gcov", "ld", "nm", "objcopy", "objdump", "strip"]

def _tool_paths(present):
    """The tool_paths dict: tc/bin/<triple>-<tool>, or the failing stub."""
    out = {}
    for t in _TOOLS:
        out[t] = "tc/bin/%s-%s" % (_TRIPLE, t) if present else "missing.sh"
    return out

def _builtin_includes(rctx, gcc):
    """GCC's own include search list, for C and C++ (absolute, real paths)."""
    dirs = []
    for lang in ["c", "c++"]:
        r = rctx.execute([gcc, "-E", "-x", lang, "-", "-v"], timeout = 30)
        on = False
        for line in r.stderr.splitlines():
            if line.startswith("#include <...> search starts here:"):
                on = True
            elif line.startswith("End of search list."):
                on = False
            elif on:
                d = str(rctx.path(line.strip()).realpath)
                if d not in dirs:
                    dirs.append(d)
    return dirs

def _impl(rctx):
    root = rctx.os.environ.get("RIO_MUSL_TOOLCHAIN", "")
    if not root:
        root = str(rctx.workspace_root) + "/.cache/toolchains/" + _TRIPLE
    gcc = rctx.path(root + "/bin/%s-gcc" % _TRIPLE)
    present = gcc.exists
    includes = []
    if present:
        rctx.symlink(root, "tc")
        includes = _builtin_includes(rctx, gcc)
    rctx.file("missing.sh", "#!/bin/sh\necho 'no riscv64-linux-musl toolchain: run tools/toolchain/build_musl_cross.sh' >&2\nexit 1\n", executable = True)
    rctx.file("BUILD.bazel", _BUILD.format(triple = _TRIPLE, tools = repr(_tool_paths(present)), includes = repr(includes)))

musl_gcc_repo = repository_rule(
    implementation = _impl,
    environ = ["RIO_MUSL_TOOLCHAIN"],
    local = True,
    doc = "The riscv64-linux-musl GCC toolchain built by tools/toolchain/build_musl_cross.sh.",
)
