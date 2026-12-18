load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")
load("//testdata/fuzz:fuzz_corpus.bzl", "fuzz_corpus")

# QuokkaOS's shell: a POSIX shell (the board's /bin/sh and login shell)
# able to run OpenRC-style init scripts. See docs/shell.md.
go_library(
    name = "shell",
    srcs = [
        "api.go",
        "builtins.go",
        "builtins_cmd.go",
        "builtins_date.go",
        "builtins_env.go",
        "builtins_flow.go",
        "builtins_fs.go",
        "builtins_io.go",
        "builtins_jobs.go",
        "builtins_misc.go",
        "builtins_proc.go",
        "builtins_text.go",
        "builtins_uptime.go",
        "builtins_vars.go",
        "completion.go",
        "editloop.go",
        "errors.go",
        "exec.go",
        "exec_compound.go",
        "exec_simple.go",
        "expand.go",
        "expand_arith.go",
        "expand_param.go",
        "expand_tilde.go",
        "fds.go",
        "fields.go",
        "glob.go",
        "interfaces.go",
        "jobs.go",
        "lookup.go",
        "models.go",
        "output.go",
        "read_split.go",
        "redirect.go",
        "shell.go",
        "special_params.go",
        "subshell.go",
        "tailfollow.go",
        "testcmd.go",
        "textargs.go",
        "traps.go",
        "utils.go",
        "vars.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/internal/shell",
    visibility = ["//userland/quokkaos:__subpackages__"],
    deps = [
        "//userland/quokkaos/internal/printfmt",
        "//userland/quokkaos/internal/shell/arith",
        "//userland/quokkaos/internal/shell/lineedit",
        "//userland/quokkaos/internal/shell/pattern",
        "//userland/quokkaos/internal/shell/port",
        "//userland/quokkaos/internal/shell/syntax",
        "//userland/quokkaos/internal/stats",
        "//userland/quokkaos/internal/strftime",
    ],
)

fuzz_corpus(
    name = "fuzz_corpus",
    package = "userland/quokkaos/internal/shell",
)

go_test(
    name = "shell_test",
    size = "medium",
    srcs = glob(["*_test.go"]),
    data = [":fuzz_corpus"] + glob(["testdata/**"]),
    embed = [":shell"],
    deps = [
        "//userland/quokkaos/internal/adapters/shellos",
        "//userland/quokkaos/internal/shell/port",
        "//userland/quokkaos/internal/shell/syntax",
    ],
)
