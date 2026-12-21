load("@rules_cc//cc:defs.bzl", "cc_library")

# The window protocol's shared layout (plan E4.6): displayd and libui.
cc_library(
    name = "protocol",
    hdrs = ["window_proto.h"],
    includes = ["."],
    visibility = ["//userland/ui:__subpackages__"],
)
