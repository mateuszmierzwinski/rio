load("@rules_cc//cc:defs.bzl", "cc_library")

# AudioLogic's DSP (Matt's, MIT): README.md. Two sets of options, as its own
# BUILD has them. The feed-forward parts take -ffast-math, which lets the FIR
# multiply-accumulate fuse. The feedback parts (the IIR biquad and everything
# that keeps state through one) must not: reassociating y[n-1]/y[n-2] moves
# the poles and breaks DC rejection.

package(default_visibility = ["//visibility:public"])

licenses(["notice"])

exports_files(["LICENSE"])

_COMMON = [
    "-O3",
    "-fno-math-errno",
    "-ftree-vectorize",
    "-Wno-unused-parameter",
]

_FEED_FORWARD = [
    "core/dsp/ambient_render.cc",
    "core/dsp/band_table.cc",
    "core/dsp/filterbank.cc",
    "core/dsp/fir_design.cc",
    "core/dsp/fir_filter.cc",
    "core/dsp/limiter.cc",
    "core/dsp/output_stage.cc",
    "core/dsp/processor.cc",
    "core/dsp/spatial_deepfield.cc",
    "core/dsp/spatial_echo.cc",
    "core/dsp/spatial_experimental.cc",
    "core/dsp/spatial_matrix.cc",
    "core/dsp/spatial_spectralx.cc",
    "core/dsp/spatial_stage.cc",
]

cc_library(
    name = "feedback",
    srcs = glob(
        ["core/dsp/*.cc"],
        exclude = _FEED_FORWARD,
    ),
    hdrs = glob(["core/dsp/*.h"]) + ["core/config.h"],
    copts = _COMMON,
)

cc_library(
    name = "audiologic",
    srcs = _FEED_FORWARD,
    hdrs = glob(["core/dsp/*.h"]) + ["core/config.h"],
    copts = _COMMON + ["-ffast-math"],
    deps = [":feedback"],
)
