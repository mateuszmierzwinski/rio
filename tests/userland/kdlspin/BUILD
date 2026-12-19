load("@rules_cc//cc:defs.bzl", "cc_binary")

# K3.2, K3.3: the program under the debugger (kernel/test/kdl_qemu_test.sh);
cc_binary(
    name = "kdlspin",
    srcs = ["kdlspin.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
)
