load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")
load("@rules_shell//shell:sh_test.bzl", "sh_test")

# planview: the dashboard, review page and validator for docs/plan/devplan.csv
# (README.md). Standard library only; the pages and their script are embedded.
#
#   bazel run //tools/planview -- -check $PWD/docs/plan/devplan.csv
exports_files(["go.mod"])

go_library(
    name = "planview_lib",
    srcs = [
        "add.go",
        "allow.go",
        "board.go",
        "board_http.go",
        "main.go",
        "plan.go",
        "review.go",
        "review_http.go",
        "shots.go",
        "update.go",
    ],
    embedsrcs = [
        "web/app.js",
        "web/board.css",
        "web/board.html",
        "web/board.js",
        "web/page.html",
        "web/review.css",
        "web/review.html",
    ],
    importpath = "mattmierzwinski.com/rio/tools/planview",
    visibility = ["//visibility:private"],
    deps = [
        "//tools/planview/internal/adapters/files",
        "//tools/planview/internal/adapters/shots",
        "//tools/planview/internal/board",
        "//tools/planview/internal/markdown",
        "//tools/planview/internal/review",
    ],
)

go_binary(
    name = "planview",
    embed = [":planview_lib"],
    visibility = ["//visibility:public"],
)

go_test(
    name = "planview_test",
    srcs = [
        "add_test.go",
        "allow_test.go",
        "board_http_test.go",
        "plan_test.go",
        "review_http_test.go",
        "shots_test.go",
        "update_test.go",
    ],
    data = ["//docs/plan:devplan.csv"],
    embed = [":planview_lib"],
    env = {"DEVPLAN_CSV": "$(rootpath //docs/plan:devplan.csv)"},
)

# The plan must validate: the same check the README asks for before a commit,
# run by `bazel test //...`.
sh_test(
    name = "devplan_check_test",
    srcs = ["devplan_check_test.sh"],
    args = [
        "$(rootpath :planview)",
        "$(rootpath //docs/plan:devplan.csv)",
    ],
    data = [
        ":planview",
        "//docs/plan:devplan.csv",
    ],
)
