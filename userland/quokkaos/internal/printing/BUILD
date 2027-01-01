load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# printing: the print service without its doors: printers, jobs, drivers,
# and the sending of a job to a printer (plan E5.7). No HTTP, no files.
go_library(
    name = "printing",
    srcs = [
        "drivers.go",
        "errors.go",
        "interfaces.go",
        "models.go",
        "send.go",
        "service.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/printing",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/ipp",
        "//userland/quokkaos/internal/raster",
    ],
)

go_test(
    name = "printing_test",
    size = "small",
    srcs = [
        "cve_test.go",
        "drivers_test.go",
        "fakes_test.go",
        "service_test.go",
        "utils_test.go",
    ],
    embed = [":printing"],
    deps = [
        "//userland/quokkaos/internal/ipp",
        "//userland/quokkaos/internal/raster",
    ],
)
