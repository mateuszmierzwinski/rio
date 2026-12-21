load("@rules_cc//cc:defs.bzl", "cc_library")
load("@rules_shell//shell:sh_test.bzl", "sh_test")

# Imagination's description of the GPU and its firmware's interface, from
# Linux under MIT (PROVENANCE.md).
cc_library(
    name = "powervr",
    srcs = [
        "compat/layout_check.c",
        "compat/pvr_device.c",
        "imagination/pvr_device_info.c",
        "imagination/pvr_stream.c",
        "imagination/pvr_stream_defs.c",
    ],
    hdrs = glob([
        "compat/**/*.h",
        "imagination/*.h",
    ]),
    copts = ["-Wno-unused-parameter", "-Wno-sign-compare"],
    includes = [
        "compat",
        "imagination",
    ],
    visibility = ["//kernel:__pkg__"],
)

# The headers alone, for the kernel's static analysis, which reads the
# sources outside the build and must find what they include.
filegroup(
    name = "analysis_headers",
    srcs = glob([
        "compat/**/*.h",
        "imagination/*.h",
    ]),
    visibility = ["//kernel:__pkg__"],
)

sh_test(
    name = "license_test",
    size = "small",
    srcs = ["license_test.sh"],
    data = glob(["imagination/*"]),
)
