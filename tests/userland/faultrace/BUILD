load("@rules_cc//cc:defs.bzl", "cc_binary")

# Fresh pages touched by several threads at once keep every store, while
# other threads map, unmap, change rights and fork beside them (plan K4.3,
# step 4b: a simple page fault under the process's own lock). The same
# static binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "faultrace_test",
    srcs = ["faultrace_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    target_compatible_with = ["//platforms:musl"],
    deps = ["//tests/userland/check"],
)
