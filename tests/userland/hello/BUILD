load("@rules_cc//cc:defs.bzl", "cc_binary")

# The first musl programs for minikern (plan B1.3, B1.4), built for the board
# with --platforms=//platforms:riscv64_linux_musl. Static, so they need no
# dynamic loader (that is B3). musl-only (target_compatible_with): a host
# without static glibc cannot link them, and a wildcard build skips them.
cc_binary(
    name = "hello_c",
    srcs = ["hello.c"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
)

cc_binary(
    name = "hello_cxx",
    srcs = ["hello_cxx.cc"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static", "-pthread"],
)

# B0.2: the same C hello linked dynamically against musl, to see what its
# dynamic loader (ld-musl) asks of the kernel. Needs /lib/ld-musl-riscv64.so.1
# on the target (Alpine has it; minikern gets it with B3).
cc_binary(
    name = "hello_c_dynamic",
    srcs = ["hello.c"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    target_compatible_with = ["//platforms:musl"],
)
