load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# rfb: the VNC (RFB 3.8) server core, view only, behind VNC authentication.
# The framebuffer and the password come in through interfaces.go.
go_library(
    name = "rfb",
    srcs = [
        "errors.go",
        "handlers.go",
        "interfaces.go",
        "lockout.go",
        "models.go",
        "output.go",
        "client.go",
        "server.go",
        "session.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/rfb",
    visibility = ["//userland/quokkaos:__subpackages__"],
)

go_test(
    name = "rfb_test",
    srcs = [
        "session_test.go",
        "utils_test.go",
    ],
    embed = [":rfb"],
)

# Rule 25: the RFB server against its product class's CVEs.
go_test(
    name = "rfb_cve_test",
    srcs = [
        "cve_test.go",
        "session_test.go",
        "utils_test.go",
    ],
    embed = [":rfb"],
)
