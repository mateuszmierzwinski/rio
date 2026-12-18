load("@rules_cc//cc:defs.bzl", "cc_binary")

# The first musl programs for minikern (plan B1.3, B1.4), built for the board
# with --platforms=//platforms:riscv64_linux_musl. Static, so they need no
# dynamic loader (that is B3); the host build makes ordinary host binaries.
cc_binary(
    name = "hello_c",
    srcs = ["hello.c"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    linkopts = ["-static"],
)

cc_binary(
    name = "hello_cxx",
    srcs = ["hello_cxx.cc"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    linkopts = ["-static", "-pthread"],
)
