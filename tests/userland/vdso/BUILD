load("@rules_cc//cc:defs.bzl", "cc_binary")

# The vDSO: the object AT_SYSINFO_EHDR names is found and read as musl reads
# it, and its __vdso_clock_gettime tells the same time as the system call,
# for every clock, from several threads. The same static binary runs on
# Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "vdso_test",
    srcs = ["vdso_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
