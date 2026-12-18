load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# A service's output, bounded. Rotation is by rename because the kernel has
# no ftruncate, lseek or pwrite — moving the file aside is the only way to
# bound a log, and renameat2 was implemented for this.
go_library(
    name = "logfile",
    srcs = ["logfile.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/logfile",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "logfile_test",
    srcs = ["logfile_test.go"],
    embed = [":logfile"],
)
