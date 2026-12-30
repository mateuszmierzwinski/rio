load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# rio-edit, Notepad (plan E4.12, P1.7): RIO's text editor, with line numbers,
# word wrap as a choice and the words of some languages in colours.
# Everything that needs no window is in :text and :page, pure and
# host-tested; build_board.sh builds /usr/bin/rio-edit.
# -O2: the tests that time a megabyte of hostile text through every scanner
# measure the code as it is built for the board, not an unoptimised build.
_COPTS = [
    "-O2",
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# The text itself: UTF-8 and line ends, the gap buffer and its line index,
# the caret's steps, undo and redo, the editor over them, matching brackets,
# searching, whole lines moved in and out, a box typed into, a file's names,
# the file read and written whole, and the settings kept between runs.
cc_library(
    name = "text",
    srcs = [
        "src/bracket.c",
        "src/buffer.c",
        "src/cursor.c",
        "src/editor.c",
        "src/endings.c",
        "src/field.c",
        "src/file.c",
        "src/find.c",
        "src/history.c",
        "src/keys.c",
        "src/lines.c",
        "src/names.c",
        "src/settings.c",
        "src/utf8.c",
    ],
    hdrs = [
        "src/bracket.h",
        "src/buffer.h",
        "src/cursor.h",
        "src/editor.h",
        "src/endings.h",
        "src/field.h",
        "src/file.h",
        "src/find.h",
        "src/history.h",
        "src/keys.h",
        "src/lines.h",
        "src/names.h",
        "src/settings.h",
        "src/utf8.h",
    ],
    copts = _COPTS,
    strip_include_prefix = "src",
)

# The text on a page: each language's words found (the engine and its
# tables, and Markdown's, HTML's and CSS's own scanners), the styles they
# give, word wrap, the lines stacked, the line numbers' column, the status
# line's words, and the arithmetic of the scroll bar, the find bar and the
# sheet.
cc_library(
    name = "page",
    srcs = [
        "src/findbar.c",
        "src/gutter.c",
        "src/markdown.c",
        "src/scrollbar.c",
        "src/sheet.c",
        "src/status.c",
        "src/style.c",
        "src/syn_code.c",
        "src/syn_css.c",
        "src/syn_html.c",
        "src/syn_markdown.c",
        "src/syn_scan.c",
        "src/syn_tables.c",
        "src/syntax.c",
        "src/view.c",
        "src/wrap.c",
    ],
    hdrs = [
        "src/findbar.h",
        "src/gutter.h",
        "src/markdown.h",
        "src/scrollbar.h",
        "src/sheet.h",
        "src/span.h",
        "src/status.h",
        "src/style.h",
        "src/syn_code.h",
        "src/syn_scan.h",
        "src/syntax.h",
        "src/view.h",
        "src/wrap.h",
    ],
    copts = _COPTS,
    linkopts = ["-lm"],
    strip_include_prefix = "src",
    deps = [
        "//userland/ui/canvas",
        ":text",
    ],
)

cc_library(
    name = "check",
    testonly = True,
    hdrs = ["test/check.h"],
    strip_include_prefix = "test",
)

cc_test(
    name = "buffer_test",
    size = "small",
    srcs = ["test/buffer_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":text",
    ],
)

cc_test(
    name = "file_test",
    size = "small",
    srcs = ["test/file_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":text",
    ],
)

# find and field: searching, counting, replacing; a box typed into.
cc_test(
    name = "find_test",
    size = "small",
    srcs = ["test/find_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":text",
    ],
)

cc_test(
    name = "history_test",
    size = "small",
    srcs = ["test/history_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":text",
    ],
)

# lines, bracket, gutter, status, findbar: the small arithmetic.
cc_test(
    name = "lines_test",
    size = "small",
    srcs = ["test/lines_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":page",
        ":text",
    ],
)

# With the megabyte lines of marks that must take one pass.
cc_test(
    name = "markdown_test",
    size = "small",
    srcs = ["test/markdown_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":page",
    ],
)

cc_test(
    name = "names_test",
    size = "small",
    srcs = ["test/names_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":page",
        ":text",
    ],
)

# In the test's own temporary folder.
cc_test(
    name = "settings_test",
    size = "small",
    srcs = ["test/settings_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":text",
    ],
)

# Random bytes and pathological nests through every scanner: only bounds and
# termination are asked.
cc_test(
    name = "syntax_hostile_test",
    size = "small",
    srcs = ["test/syntax_hostile_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":page",
    ],
)

# What each language colours, and a megabyte of each hostile pattern in each, timed.
cc_test(
    name = "syntax_test",
    size = "small",
    srcs = ["test/syntax_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":page",
    ],
)

cc_test(
    name = "text_test",
    size = "small",
    srcs = ["test/text_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":text",
    ],
)

cc_test(
    name = "view_test",
    size = "small",
    srcs = ["test/view_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":page",
        ":text",
    ],
)

cc_test(
    name = "wrap_test",
    size = "small",
    srcs = ["test/wrap_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":page",
    ],
)

# The window: built for the board by build_board.sh; this target keeps it
# compiling.
cc_binary(
    name = "rio-edit",
    srcs = [
        "src/chooser.c",
        "src/chooser.h",
        "src/edit_main.c",
        "src/faces.c",
        "src/faces.h",
        "src/paint.c",
        "src/paint.h",
        "src/window_ask.c",
        "src/window_ask.h",
    ],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        "//userland/ui/canvas",
        "//userland/ui/libui",
        "//userland/ui/protocol:clipboard",
        ":page",
        ":text",
    ],
)
