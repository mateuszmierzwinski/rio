load("@rules_cc//cc:defs.bzl", "cc_library")

# Lua 5.4.7 (MIT): README.md.
package(default_visibility = ["//visibility:public"])

licenses(["notice"])

cc_library(
    name = "lua",
    srcs = glob(["src/*.c"]),
    hdrs = glob(["src/*.h"]),
    copts = [
        "-std=gnu99",
        "-O2",
        "-DLUA_USE_POSIX",
        "-w",
    ],
    includes = ["src"],
    linkopts = ["-lm"],
)
