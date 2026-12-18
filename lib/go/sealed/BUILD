load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

# gazelle:prefix mattmierzwinski.com/rio/lib/go/sealed

# Secrets at rest: AES-256-GCM, a random nonce per value, optional associated
# data binding a secret to its name. Token format unchanged from the vault it
# came from, so existing values still open. Stdlib only.
#
# Promoted out of workers/scheduled_workers/internal/adapters/vaultcrypto on
# 2026-10-16 (Rule 5 across projects): pocketd's settings became the second
# user, and the associated-data variant was added for it.
#
# Imported in RIO by:
#   //userland/quokkaos
package(default_visibility = ["//visibility:public"])

exports_files(["go.mod"])

go_library(
    name = "sealed",
    srcs = [
        "errors.go",
        "interfaces.go",
        "sealed.go",
    ],
    importpath = "mattmierzwinski.com/rio/lib/go/sealed",
    visibility = ["//visibility:public"],
)

go_test(
    name = "sealed_test",
    srcs = ["sealed_test.go"],
    embed = [":sealed"],
)
