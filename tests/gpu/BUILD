load("@rules_shell//shell:sh_binary.bzl", "sh_binary")

# The ladder in one command (plan A7.10): bazel run //tests/gpu:run_ladder -- -o $PWD/r.json
# (not "ladder": that output path would collide with the ladder/ package)
sh_binary(
    name = "run_ladder",
    srcs = ["run_ladder.sh"],
    data = [
        "//tests/gpu/ladder:t1_instance",
        "//tests/gpu/ladder:t2_buffer",
        "//tests/gpu/ladder:t3_transfer",
        "//tests/gpu/ladder:t4_compute",
        "//tests/gpu/ladder:t5_triangle",
        "//tests/gpu/ladder:t6_texture",
        "//tests/gpu/ladder:t7_blur",
    ],
)
