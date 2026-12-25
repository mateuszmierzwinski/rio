load("@rules_cc//cc:defs.bzl", "cc_binary")

# Maps a large file privately when free memory is plentiful and in small
# pieces: the kernel keeps a mapped file as one run of frames, and must find
# one by giving up the caches' clean pages (kernel/mem.h, mem_alloc_user_run).
# `bigrun <directory>` writes about as much as is free there, and removes it.
# musl-only.
cc_binary(
    name = "bigrun",
    srcs = ["bigrun.c"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    linkopts = ["-static"],
    target_compatible_with = ["//platforms:musl"],
)
