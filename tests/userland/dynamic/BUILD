load("@rules_cc//cc:defs.bzl", "cc_binary")

# B3.1-B3.5: what a dynamic loader needs of a kernel, asked by a dynamic
# program, a library it is linked with and one it opens later. The same files
# run on Linux (the reference) and minikern, with the toolchain's libc.so as
# /lib/ld-musl-riscv64.so.1. musl-only.
COPTS = [
    "-Wall",
    "-Wextra",
    "-Werror",
    "-fPIC",
]

MUSL = ["//platforms:musl"]

cc_binary(
    name = "libdynlinked.so",
    srcs = ["dynlinked.c"],
    copts = COPTS,
    linkopts = ["-Wl,-soname,libdynlinked.so"],
    linkshared = True,
    target_compatible_with = MUSL,
)

cc_binary(
    name = "libdynopened.so",
    srcs = ["dynopened.c"],
    copts = COPTS,
    linkopts = [
        "-Wl,-soname,libdynopened.so",
        "-Wl,-z,relro,-z,now",
    ],
    linkshared = True,
    target_compatible_with = MUSL,
)

cc_binary(
    name = "dyn_test",
    srcs = [
        "dyn_test.c",
        ":libdynlinked.so",
    ],
    copts = COPTS,
    linkopts = [
        "-pthread",
        "-ldl",
        "-rdynamic",
    ],
    target_compatible_with = MUSL,
    deps = ["//tests/userland/check"],
)
