load("@rules_cc//cc:defs.bzl", "cc_binary")

# A file on disk mapped MAP_SHARED and written: every mapping of it, in any
# process, sees a store at once, a descriptor reads it, and the file has it
# when the mappings are gone (kernel/sharedfile.h). What SQLite's write-ahead
# log needs of its -shm file. The same static binary runs on Linux (the
# reference) and minikern. musl-only.
cc_binary(
    name = "sharedmap_test",
    srcs = ["sharedmap_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    linkopts = ["-static"],
    target_compatible_with = ["//platforms:musl"],
    deps = ["//tests/userland/check"],
)
