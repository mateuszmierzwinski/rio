load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# rio-edit (plan E4.12): a plain text editor of the toolkit that understands
# Markdown. Everything that needs no window is in :text and :page, pure and
# host-tested; build_board.sh builds /usr/bin/rio-edit.
_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# The text itself: UTF-8 and line ends, the gap buffer and its line index,
# the caret's steps, undo and redo, the editor over them, a file's names,
# and the file read and written whole.
cc_library(
    name = "text",
    srcs = [
        "src/buffer.c",
        "src/cursor.c",
        "src/editor.c",
        "src/endings.c",
        "src/file.c",
        "src/history.c",
        "src/keys.c",
        "src/names.c",
        "src/utf8.c",
    ],
    hdrs = [
        "src/buffer.h",
        "src/cursor.h",
        "src/editor.h",
        "src/endings.h",
        "src/file.h",
        "src/history.h",
        "src/keys.h",
        "src/names.h",
        "src/utf8.h",
    ],
    copts = _COPTS,
    strip_include_prefix = "src",
)

# The text on a page: Markdown's structure found, the styles it gives, word
# wrap, the lines stacked, the scroll bar's arithmetic, the sheet's places.
cc_library(
    name = "page",
    srcs = [
        "src/markdown.c",
        "src/scrollbar.c",
        "src/sheet.c",
        "src/style.c",
        "src/view.c",
        "src/wrap.c",
    ],
    hdrs = [
        "src/markdown.h",
        "src/scrollbar.h",
        "src/sheet.h",
        "src/style.h",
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
