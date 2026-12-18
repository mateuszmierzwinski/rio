load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# codec: base64, base32, the digest commands (md5sum, sha*sum), cksum, sum
# and od, GNU coreutils style.
go_library(
    name = "codec",
    srcs = [
        "base.go",
        "basecodec.go",
        "checksums.go",
        "errors.go",
        "hashcheck.go",
        "hashsum.go",
        "input.go",
        "interfaces.go",
        "models.go",
        "od.go",
        "oddump.go",
        "odkinds.go",
        "output.go",
        "sumtools.go",
        "tools.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/codec",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/coreutils",
        "//userland/quokkaos/internal/getopt",
    ],
)

go_test(
    name = "codec_test",
    size = "small",
    srcs = [
        "base_test.go",
        "cve_test.go",
        "hashsum_test.go",
        "internals_test.go",
        "od_test.go",
        "sumtools_test.go",
        "utils_test.go",
    ],
    embed = [":codec"],
    deps = ["//userland/quokkaos/internal/coreutils/coretest"],
)
