/* syntax: what each language colours, what a line leaves open for the next, the language a file's name says; hostile lines scanned in one pass, and timed. */
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "check.h"
#include "syn_code.h"
#include "syntax.h"

#define ROOM 64u

static struct span span[ROOM];

static struct syn_line scan(enum syn_language language, const char *text, uint32_t state) {
    return syn_scan(language, text, (uint32_t)strlen(text), state, span, ROOM);
}

/* Whether some span is exactly the bytes `words` of `text` (where they first stand), in `class`. */
static bool classed(const char *text, const struct syn_line *line, const char *words, uint8_t class) {
    const char *at = strstr(text, words);
    for (uint32_t i = 0; at != NULL && i < line->spans; i++) {
        if (span[i].start == (uint32_t)(at - text) && span[i].end - span[i].start == strlen(words) && span[i].style == class) {
            return true;
        }
    }
    return false;
}

/* Whether no span touches the bytes `words` of `text`. */
static bool plain(const char *text, const struct syn_line *line, const char *words) {
    const char *at = strstr(text, words);
    uint32_t from = at != NULL ? (uint32_t)(at - text) : 0, to = from + (uint32_t)strlen(words);
    for (uint32_t i = 0; i < line->spans; i++) {
        if (span[i].start < to && span[i].end > from) {
            return false;
        }
    }
    return at != NULL;
}

/* Whether the spans are in order, inside the line, none empty or overlapping, each of a class. */
static bool spans_are_sound(const struct span *spans, const struct syn_line *line, uint32_t n) {
    uint32_t end = 0;
    for (uint32_t i = 0; i < line->spans; i++) {
        if (spans[i].start < end || spans[i].end <= spans[i].start || spans[i].end > n || spans[i].style == SYN_TEXT || spans[i].style >= SYN_CLASSES) {
            return false;
        }
        end = spans[i].end;
    }
    return line->ground < SYN_CLASSES;
}

/* ── the engine's languages ────────────────────────────────────────────── */

static void test_c(void) {
    const char *text = "int x = 0x1f; /* c */ return \"a\\\"b\" + 'c' + 1.5e-3f; // end";
    struct syn_line line = scan(LANG_C, text, SYN_START);
    CHECK(line.state == SYN_START && line.ground == SYN_TEXT && spans_are_sound(span, &line, (uint32_t)strlen(text)));
    CHECK(classed(text, &line, "int", SYN_TYPE) && classed(text, &line, "0x1f", SYN_NUMBER) && classed(text, &line, "/* c */", SYN_COMMENT));
    CHECK(classed(text, &line, "return", SYN_KEYWORD) && classed(text, &line, "\"a\\\"b\"", SYN_STRING) && classed(text, &line, "'c'", SYN_STRING));
    CHECK(classed(text, &line, "1.5e-3f", SYN_NUMBER) && classed(text, &line, "// end", SYN_COMMENT) && plain(text, &line, "x"));
    text = "returned = x1 + interior;"; /* words that only hold a keyword or a digit */
    line = scan(LANG_C, text, SYN_START);
    CHECK(line.spans == 0);
    text = "char *s = \"never closed";
    line = scan(LANG_C, text, SYN_START);
    CHECK(classed(text, &line, "\"never closed", SYN_STRING) && line.state == SYN_START); /* it ends with its line */
    text = "char c = '\\\\'; int y;"; /* an escaped backslash does not escape the quote after it */
    line = scan(LANG_C, text, SYN_START);
    CHECK(classed(text, &line, "'\\\\'", SYN_STRING) && classed(text, &line, "int", SYN_TYPE));
}

static void test_c_comments_run_over_lines(void) {
    const char *text = "a = 1; /* open";
    struct syn_line line = scan(LANG_C, text, SYN_START), inside;
    CHECK(classed(text, &line, "/* open", SYN_COMMENT) && line.state != SYN_START);
    text = "int still \"comment\"";
    inside = scan(LANG_C, text, line.state);
    CHECK(inside.spans == 1 && span[0].start == 0 && span[0].end == strlen(text) && span[0].style == SYN_COMMENT && inside.state == line.state);
    CHECK(scan(LANG_C, "", line.state).state == line.state); /* an empty line keeps it open */
    text = "end */ int z;";
    inside = scan(LANG_C, text, line.state);
    CHECK(classed(text, &inside, "end */", SYN_COMMENT) && classed(text, &inside, "int", SYN_TYPE) && inside.state == SYN_START);
}

static void test_c_preprocessor(void) {
    const char *text = "  #include <stdio.h> // io";
    struct syn_line line = scan(LANG_C, text, SYN_START), next;
    CHECK(line.ground == SYN_PREPROC && classed(text, &line, "<stdio.h>", SYN_STRING) && classed(text, &line, "// io", SYN_COMMENT));
    CHECK(line.state == SYN_START);
    text = "#define MAX(a, b) 10 + \"s\" \\";
    line = scan(LANG_C, text, SYN_START);
    CHECK(line.ground == SYN_PREPROC && line.spans == 1 && classed(text, &line, "\"s\"", SYN_STRING)); /* its numbers and words are the line's ink */
    CHECK(line.state != SYN_START); /* the backslash carries it on */
    text = "    return 2";
    next = scan(LANG_C, text, line.state);
    CHECK(next.ground == SYN_PREPROC && next.spans == 0 && next.state == SYN_START);
    text = "x = a < b; #not at the start";
    line = scan(LANG_C, text, SYN_START);
    CHECK(line.ground == SYN_TEXT && line.spans == 0); /* '<' opens a string only after #include, '#' counts only first */
}

static void test_go(void) {
    const char *text = "func f() string { return `raw \\` + \"s\" } // c";
    struct syn_line line = scan(LANG_GO, text, SYN_START), next;
    CHECK(classed(text, &line, "func", SYN_KEYWORD) && classed(text, &line, "string", SYN_TYPE) && classed(text, &line, "return", SYN_KEYWORD));
    CHECK(classed(text, &line, "`raw \\`", SYN_STRING) && classed(text, &line, "\"s\"", SYN_STRING)); /* a backslash is only itself in a raw string */
    CHECK(classed(text, &line, "// c", SYN_COMMENT) && line.state == SYN_START);
    text = "s := `one";
    line = scan(LANG_GO, text, SYN_START);
    CHECK(classed(text, &line, "`one", SYN_STRING) && line.state != SYN_START); /* a raw string runs over lines */
    text = "two` + 3";
    next = scan(LANG_GO, text, line.state);
    CHECK(classed(text, &next, "two`", SYN_STRING) && classed(text, &next, "3", SYN_NUMBER) && next.state == SYN_START);
    text = "s := \"one";
    CHECK(scan(LANG_GO, text, SYN_START).state == SYN_START); /* an ordinary string does not */
}

static void test_python(void) {
    const char *text = "def f(x): return 'a' + \"b\" # note";
    struct syn_line line = scan(LANG_PYTHON, text, SYN_START), next;
    CHECK(classed(text, &line, "def", SYN_KEYWORD) && classed(text, &line, "return", SYN_KEYWORD) && classed(text, &line, "'a'", SYN_STRING));
    CHECK(classed(text, &line, "\"b\"", SYN_STRING) && classed(text, &line, "# note", SYN_COMMENT));
    text = "x = \"\"\"doc 'it' \"q\"";
    line = scan(LANG_PYTHON, text, SYN_START);
    CHECK(line.spans == 1 && span[0].start == 4 && span[0].end == strlen(text) && line.state != SYN_START);
    text = "ends\"\"\" + None  # c";
    next = scan(LANG_PYTHON, text, line.state);
    CHECK(classed(text, &next, "ends\"\"\"", SYN_STRING) && classed(text, &next, "None", SYN_TYPE) && classed(text, &next, "# c", SYN_COMMENT));
    CHECK(next.state == SYN_START);
    text = "y = '''one''' + ''";
    line = scan(LANG_PYTHON, text, SYN_START);
    CHECK(classed(text, &line, "'''one'''", SYN_STRING) && line.state == SYN_START && line.spans == 2);
    text = "z = '''open";
    line = scan(LANG_PYTHON, text, SYN_START);
    CHECK(scan(LANG_PYTHON, "still \"\"\" open", line.state).state == line.state); /* the other quote's three do not close it */
}

static void test_javascript_and_json(void) {
    const char *text = "const $x = `tpl ${a}`; let y = /* c */ null; // end";
    struct syn_line line = scan(LANG_JAVASCRIPT, text, SYN_START), next;
    CHECK(classed(text, &line, "const", SYN_KEYWORD) && classed(text, &line, "`tpl ${a}`", SYN_STRING) && classed(text, &line, "let", SYN_KEYWORD));
    CHECK(classed(text, &line, "/* c */", SYN_COMMENT) && classed(text, &line, "null", SYN_TYPE) && classed(text, &line, "// end", SYN_COMMENT));
    CHECK(plain(text, &line, "$x"));
    text = "t = `open";
    line = scan(LANG_JAVASCRIPT, text, SYN_START);
    next = scan(LANG_JAVASCRIPT, "shut` + 1", line.state);
    CHECK(line.state != SYN_START && next.state == SYN_START && next.spans == 2 && span[0].style == SYN_STRING && span[1].style == SYN_NUMBER);
    text = "{\"key\" : \"value\", \"n\": -1.5e3, \"t\": true, \"z\": null}";
    line = scan(LANG_JSON, text, SYN_START);
    CHECK(classed(text, &line, "\"key\"", SYN_KEY) && classed(text, &line, "\"value\"", SYN_STRING) && classed(text, &line, "\"n\"", SYN_KEY));
    CHECK(classed(text, &line, "1.5e3", SYN_NUMBER) && classed(text, &line, "true", SYN_KEYWORD) && classed(text, &line, "null", SYN_KEYWORD));
    CHECK(scan(LANG_JSON, "// no comments in JSON", SYN_START).spans == 0);
}

static void test_shell(void) {
    const char *text = "if [ -f \"$HOME/x\" ]; then echo ${name}#1 $1 $? 'lit\\'; fi # done";
    struct syn_line line = scan(LANG_SHELL, text, SYN_START), next;
    CHECK(classed(text, &line, "if", SYN_KEYWORD) && classed(text, &line, "\"$HOME/x\"", SYN_STRING) && classed(text, &line, "then", SYN_KEYWORD));
    CHECK(classed(text, &line, "echo", SYN_TYPE) && classed(text, &line, "${name}", SYN_VARIABLE) && classed(text, &line, "$1", SYN_VARIABLE));
    CHECK(classed(text, &line, "$?", SYN_VARIABLE) && classed(text, &line, "'lit\\'", SYN_STRING)); /* no escapes inside single quotes */
    CHECK(classed(text, &line, "fi", SYN_KEYWORD) && classed(text, &line, "# done", SYN_COMMENT)); /* and the '#' after a word, before "$1", was no comment */
    text = "echo \"one";
    line = scan(LANG_SHELL, text, SYN_START);
    next = scan(LANG_SHELL, "two\" three", line.state);
    CHECK(line.state != SYN_START && next.state == SYN_START && next.spans == 1 && span[0].end == 4); /* a shell's strings run over lines */
    CHECK(scan(LANG_SHELL, "a $ b ${open", SYN_START).state == SYN_START);
}

static void test_settings_files(void) {
    const char *text = "  [section.one]";
    struct syn_line line = scan(LANG_CONF, text, SYN_START);
    CHECK(classed(text, &line, "[section.one]", SYN_TYPE));
    text = "listen-port = 8080 # the port";
    line = scan(LANG_CONF, text, SYN_START);
    CHECK(classed(text, &line, "listen-port", SYN_KEY) && classed(text, &line, "8080", SYN_NUMBER) && classed(text, &line, "# the port", SYN_COMMENT));
    text = "name: \"web\" yes";
    line = scan(LANG_CONF, text, SYN_START);
    CHECK(classed(text, &line, "name", SYN_KEY) && classed(text, &line, "\"web\"", SYN_STRING) && classed(text, &line, "yes", SYN_KEYWORD));
    text = "- item: true";
    line = scan(LANG_CONF, text, SYN_START);
    CHECK(classed(text, &line, "item", SYN_KEY) && classed(text, &line, "true", SYN_KEYWORD));
    text = "; an .ini's comment";
    line = scan(LANG_CONF, text, SYN_START);
    CHECK(line.spans == 1 && span[0].style == SYN_COMMENT && span[0].end == strlen(text));
    text = "url = http://host/a;b#frag";
    line = scan(LANG_CONF, text, SYN_START);
    CHECK(line.spans == 1 && classed(text, &line, "url", SYN_KEY)); /* ';' and '#' inside a value are the value's */
    CHECK(scan(LANG_CONF, "just some words", SYN_START).spans == 0 && scan(LANG_CONF, "[never closed", SYN_START).spans == 0);
    CHECK(scan(LANG_CONF, "s = \"open", SYN_START).state == SYN_START);
}

/* ── the scanners of their own ─────────────────────────────────────────── */

static void test_html(void) {
    const char *text = "<a href=\"x.html\" class=big hidden>text &amp; more &nope</a><br/><!-- c -->";
    struct syn_line line = scan(LANG_HTML, text, SYN_START);
    CHECK(spans_are_sound(span, &line, (uint32_t)strlen(text)) && line.state == SYN_START);
    CHECK(classed(text, &line, "<a", SYN_TAG) && classed(text, &line, "href", SYN_ATTRIBUTE) && classed(text, &line, "\"x.html\"", SYN_STRING));
    CHECK(classed(text, &line, "class", SYN_ATTRIBUTE) && classed(text, &line, "big", SYN_STRING) && classed(text, &line, "hidden", SYN_ATTRIBUTE));
    CHECK(classed(text, &line, "&amp;", SYN_ENTITY) && plain(text, &line, "&nope") && classed(text, &line, "</a", SYN_TAG));
    CHECK(classed(text, &line, "<br", SYN_TAG) && classed(text, &line, "<!-- c -->", SYN_COMMENT) && plain(text, &line, "text "));
    text = "<!DOCTYPE html>";
    line = scan(LANG_HTML, text, SYN_START);
    CHECK(line.spans == 1 && span[0].style == SYN_PREPROC && span[0].end == strlen(text));
    text = "a < b and 1<2 <<<";
    CHECK(scan(LANG_HTML, text, SYN_START).spans == 0); /* a '<' with no name after it is a character */
}

static void test_html_runs_over_lines(void) {
    const char *text = "<p>one <!-- open";
    struct syn_line line = scan(LANG_HTML, text, SYN_START), next;
    CHECK(line.state != SYN_START);
    text = "<b>still</b> --> <i>";
    next = scan(LANG_HTML, text, line.state);
    CHECK(classed(text, &next, "<b>still</b> -->", SYN_COMMENT) && classed(text, &next, "<i", SYN_TAG) && next.state == SYN_START);
    line = scan(LANG_HTML, "<div", SYN_START); /* a tag not yet closed */
    text = "  id=\"main\" title='two";
    next = scan(LANG_HTML, text, line.state);
    CHECK(line.state != SYN_START && classed(text, &next, "id", SYN_ATTRIBUTE) && classed(text, &next, "'two", SYN_STRING) && next.state != line.state);
    text = "lines' lang=en>body";
    line = scan(LANG_HTML, text, next.state); /* a value not yet closed, in single quotes */
    CHECK(classed(text, &line, "lines'", SYN_STRING) && classed(text, &line, "lang", SYN_ATTRIBUTE) && classed(text, &line, "en", SYN_STRING));
    CHECK(line.state == SYN_START && plain(text, &line, "body"));
}

static void test_html_holds_css_and_javascript(void) {
    const char *text = "<style>p { color: #fff; }</style><b>";
    struct syn_line line = scan(LANG_HTML, text, SYN_START), next;
    CHECK(classed(text, &line, "p", SYN_SELECTOR) && classed(text, &line, "color", SYN_PROPERTY) && classed(text, &line, "#fff", SYN_COLOUR));
    CHECK(classed(text, &line, "</style", SYN_TAG) && classed(text, &line, "<b", SYN_TAG) && line.state == SYN_START);
    CHECK(spans_are_sound(span, &line, (uint32_t)strlen(text)));
    line = scan(LANG_HTML, "<style type=\"text/css\">", SYN_START);
    text = "a { margin: 2px; /* open";
    next = scan(LANG_HTML, text, line.state);
    CHECK(line.state != SYN_START && classed(text, &next, "margin", SYN_PROPERTY) && classed(text, &next, "/* open", SYN_COMMENT));
    text = "<b> */ width: 1em } </STYLE> <b>"; /* CSS's own state rides along: a comment, then a property */
    line = scan(LANG_HTML, text, next.state);
    CHECK(classed(text, &line, "<b> */", SYN_COMMENT) && classed(text, &line, "width", SYN_PROPERTY) && classed(text, &line, "</STYLE", SYN_TAG));
    CHECK(line.state == SYN_START);
    text = "<script>var s = `open";
    line = scan(LANG_HTML, text, SYN_START);
    CHECK(classed(text, &line, "var", SYN_KEYWORD) && classed(text, &line, "`open", SYN_STRING) && line.state != SYN_START);
    text = "<p>` + 1; // c</script><i>"; /* the template literal ends, a comment begins, and the tag ends the script whatever it is in */
    next = scan(LANG_HTML, text, line.state);
    CHECK(classed(text, &next, "<p>`", SYN_STRING) && classed(text, &next, "1", SYN_NUMBER) && classed(text, &next, "// c", SYN_COMMENT));
    CHECK(classed(text, &next, "</script", SYN_TAG) && classed(text, &next, "<i", SYN_TAG) && next.state == SYN_START);
}

static void test_css(void) {
    const char *text = "a:hover, .box > #id { color: red !important; margin: -1.5em 10% .5px; background: url(\"x.png\") #1a2B3c; }";
    struct syn_line line = scan(LANG_CSS, text, SYN_START);
    CHECK(spans_are_sound(span, &line, (uint32_t)strlen(text)) && line.state == SYN_START);
    CHECK(classed(text, &line, "a:hover", SYN_SELECTOR) && classed(text, &line, ".box", SYN_SELECTOR) && classed(text, &line, "#id", SYN_SELECTOR));
    CHECK(classed(text, &line, "color", SYN_PROPERTY) && plain(text, &line, "red") && classed(text, &line, "!important", SYN_KEYWORD));
    CHECK(classed(text, &line, "-1.5em", SYN_NUMBER) && classed(text, &line, "10%", SYN_NUMBER) && classed(text, &line, ".5px", SYN_NUMBER));
    CHECK(classed(text, &line, "background", SYN_PROPERTY) && classed(text, &line, "\"x.png\"", SYN_STRING) && classed(text, &line, "#1a2B3c", SYN_COLOUR));
    text = "@media (min-width: 600px) { b { top: 0 } }";
    line = scan(LANG_CSS, text, SYN_START);
    CHECK(classed(text, &line, "@media", SYN_AT_RULE) && classed(text, &line, "600px", SYN_NUMBER) && plain(text, &line, "min-width"));
    CHECK(classed(text, &line, "b", SYN_SELECTOR) && classed(text, &line, "top", SYN_PROPERTY) && line.state == SYN_START); /* its block holds rules */
    text = "@font-face { font-family: x }";
    line = scan(LANG_CSS, text, SYN_START);
    CHECK(classed(text, &line, "@font-face", SYN_AT_RULE) && classed(text, &line, "font-family", SYN_PROPERTY)); /* this one's holds declarations */
    text = "@import url(a.css); b { }";
    line = scan(LANG_CSS, text, SYN_START);
    CHECK(classed(text, &line, "@import", SYN_AT_RULE) && classed(text, &line, "b", SYN_SELECTOR) && plain(text, &line, "url"));
}

static void test_css_runs_over_lines(void) {
    const char *text = "h1 { /* open";
    struct syn_line line = scan(LANG_CSS, text, SYN_START), next;
    CHECK(classed(text, &line, "h1", SYN_SELECTOR) && classed(text, &line, "/* open", SYN_COMMENT) && line.state != SYN_START);
    text = "color: no */ color: blue;";
    next = scan(LANG_CSS, text, line.state);
    CHECK(classed(text, &next, "color: no */", SYN_COMMENT) && next.spans == 2 && span[1].style == SYN_PROPERTY && next.state != SYN_START);
    text = "  width:";
    line = scan(LANG_CSS, text, next.state); /* a value on the next line */
    text = "    12px; height: 1px }";
    next = scan(LANG_CSS, text, line.state);
    CHECK(classed(text, &next, "12px", SYN_NUMBER) && classed(text, &next, "height", SYN_PROPERTY) && next.state == SYN_START);
    CHECK(scan(LANG_CSS, "a { b: \"open", SYN_START).spans == 3); /* a string ends with its line */
}

static void test_markdown_is_colours(void) {
    const char *text = "## Title *em* and `code`";
    struct syn_line line = scan(LANG_MARKDOWN, text, SYN_START), inside;
    CHECK(line.ground == SYN_HEADING && classed(text, &line, "##", SYN_MARK) && classed(text, &line, "em", SYN_EMPHASIS));
    CHECK(classed(text, &line, "code", SYN_CODE) && spans_are_sound(span, &line, (uint32_t)strlen(text)));
    text = "- a **strong** [link](http://x) item";
    line = scan(LANG_MARKDOWN, text, SYN_START);
    CHECK(line.ground == SYN_TEXT && classed(text, &line, "-", SYN_BULLET) && classed(text, &line, "strong", SYN_STRONG));
    CHECK(classed(text, &line, "link", SYN_LINK) && classed(text, &line, "http://x", SYN_MARK) && classed(text, &line, "**", SYN_MARK));
    CHECK(scan(LANG_MARKDOWN, "> quoted", SYN_START).ground == SYN_QUOTE && scan(LANG_MARKDOWN, "plain words", SYN_START).spans == 0);
    line = scan(LANG_MARKDOWN, "```c", SYN_START);
    inside = scan(LANG_MARKDOWN, "# no heading *here*", line.state);
    CHECK(line.ground == SYN_MARK && line.state != SYN_START && inside.ground == SYN_CODE && inside.spans == 0 && inside.state == line.state);
    CHECK(scan(LANG_MARKDOWN, "```", line.state).state == SYN_START);
}

static void test_plain_text_has_no_colours(void) {
    struct syn_line line = scan(LANG_PLAIN, "int /* x */ \"s\" <b> # *a*", 77u);
    CHECK(line.spans == 0 && line.state == SYN_START && line.ground == SYN_TEXT);
    line = scan((enum syn_language)99, "int x;", SYN_START); /* a language that is none: plain */
    CHECK(line.spans == 0 && strcmp(syn_language_name((enum syn_language)99), syn_language_name(LANG_PLAIN)) == 0);
}

/* ── names, tables, room ───────────────────────────────────────────────── */

static void test_the_language_a_name_says(void) {
    CHECK(syn_language_of_name("/a/b.md") == LANG_MARKDOWN && syn_language_of_name("README.MD") == LANG_MARKDOWN);
    CHECK(syn_language_of_name("x.Markdown") == LANG_MARKDOWN && syn_language_of_name("index.html") == LANG_HTML);
    CHECK(syn_language_of_name("a.htm") == LANG_HTML && syn_language_of_name("site.css") == LANG_CSS && syn_language_of_name("app.js") == LANG_JAVASCRIPT);
    CHECK(syn_language_of_name("pkg.json") == LANG_JSON && syn_language_of_name("/src/main.c") == LANG_C && syn_language_of_name("ui.h") == LANG_C);
    CHECK(syn_language_of_name("a.cpp") == LANG_C && syn_language_of_name("a.hpp") == LANG_C && syn_language_of_name("main.go") == LANG_GO);
    CHECK(syn_language_of_name("t.py") == LANG_PYTHON && syn_language_of_name("run.sh") == LANG_SHELL && syn_language_of_name("/root/.bashrc") == LANG_SHELL);
    CHECK(syn_language_of_name("a.conf") == LANG_CONF && syn_language_of_name("a.ini") == LANG_CONF && syn_language_of_name("a.toml") == LANG_CONF);
    CHECK(syn_language_of_name("a.yaml") == LANG_CONF && syn_language_of_name("a.yml") == LANG_CONF);
    CHECK(syn_language_of_name("notes.txt") == LANG_PLAIN && syn_language_of_name("md") == LANG_PLAIN && syn_language_of_name("") == LANG_PLAIN);
    CHECK(syn_language_of_name("/a.md/file") == LANG_PLAIN && syn_language_of_name("x.mdx") == LANG_PLAIN && syn_language_of_name(".md.bak") == LANG_PLAIN);
    CHECK(syn_language_of_name("Makefile") == LANG_PLAIN && syn_language_of_name("a.c.orig") == LANG_PLAIN);
}

static void test_every_language_has_a_name(void) {
    for (int language = 0; language < LANGUAGES; language++) {
        const char *name = syn_language_name((enum syn_language)language);
        CHECK(name != NULL && name[0] != '\0');
        for (int other = 0; other < language; other++) {
            CHECK(strcmp(name, syn_language_name((enum syn_language)other)) != 0);
        }
    }
}

/* The engine searches a list by halves: one out of strcmp's order would hide names. */
static bool is_in_order(const char *const *list, uint32_t count) {
    for (uint32_t i = 1; i < count; i++) {
        if (strcmp(list[i - 1u], list[i]) >= 0) {
            return false;
        }
    }
    return true;
}

static void test_the_tables_lists_are_in_order(void) {
    const struct syn_code_table *const tables[] = {&syn_table_c,      &syn_table_go,    &syn_table_javascript, &syn_table_json,
                                                    &syn_table_python, &syn_table_shell, &syn_table_conf};
    for (size_t i = 0; i < sizeof tables / sizeof tables[0]; i++) {
        CHECK(tables[i]->keyword_count != 0 && is_in_order(tables[i]->keywords, tables[i]->keyword_count));
        CHECK(is_in_order(tables[i]->types, tables[i]->type_count));
    }
    CHECK(!is_in_order((const char *const[]){"b", "a"}, 2) && !is_in_order((const char *const[]){"a", "a"}, 2));
}

static void test_spans_past_the_room_are_left_out(void) {
    char text[1024] = "";
    struct syn_line line;
    for (int i = 0; i < 100; i++) {
        strcat(text, "1 \"s\" ");
    }
    strcat(text, "/* open");
    line = scan(LANG_C, text, SYN_START);
    CHECK(line.spans == ROOM && spans_are_sound(span, &line, (uint32_t)strlen(text)));
    CHECK(line.state != SYN_START); /* what could not be written was still read */
    CHECK(syn_scan(LANG_C, text, (uint32_t)strlen(text), SYN_START, NULL, 0).spans == 0); /* no room at all: nothing written */
    CHECK(syn_scan(LANG_HTML, "<a b=c>", 7, SYN_START, NULL, 0).spans == 0 && syn_scan(LANG_CSS, "a{b:1}", 6, SYN_START, NULL, 0).spans == 0);
    CHECK(syn_scan(LANG_MARKDOWN, "*a* `b`", 7, SYN_START, NULL, 0).spans == 0);
}

/* ── hostile lines ─────────────────────────────────────────────────────── */

static double seconds_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

#define HOSTILE_BYTES (1u << 20)
#define HOSTILE_SPANS 4096u
#define HOSTILE_SECONDS 1.0 /* a megabyte takes tens of milliseconds when the scan is one pass; a scan that looks ahead from every mark takes minutes */

/* A megabyte scanned inside the time a single pass takes, with sound spans; the state it leaves. */
static uint32_t scan_the_megabyte(enum syn_language language, const char *unit, const char *text, uint32_t state) {
    static struct span many[HOSTILE_SPANS];
    double began = seconds_now(), took;
    struct syn_line line = syn_scan(language, text, HOSTILE_BYTES, state, many, HOSTILE_SPANS);
    took = seconds_now() - began;
    if (took > HOSTILE_SECONDS) {
        fprintf(stderr, "%s: a megabyte of \"%s\" took %.2f s\n", syn_language_name(language), unit, took);
        failures++;
    }
    CHECK(line.spans <= HOSTILE_SPANS && spans_are_sound(many, &line, HOSTILE_BYTES));
    return line.state;
}

/* A megabyte made of `unit` over and over, scanned in every language: as a
 * text's first line, and again after itself when it left something open. */
static void scan_a_megabyte_of(const char *unit) {
    char *text = malloc(HOSTILE_BYTES);
    size_t unit_bytes = strlen(unit);
    CHECK(text != NULL);
    for (size_t i = 0; text != NULL && i < HOSTILE_BYTES; i++) {
        text[i] = unit[i % unit_bytes];
    }
    for (int language = 0; text != NULL && language < LANGUAGES; language++) {
        uint32_t left = scan_the_megabyte((enum syn_language)language, unit, text, SYN_START);
        if (left != SYN_START) {
            (void)scan_the_megabyte((enum syn_language)language, unit, text, left);
        }
    }
    free(text);
}

static void test_hostile_lines_take_one_pass(void) {
    static const char *const units[] = {
        "\"", "'", "`", "\"\"\"", "'''", "\\", "\\\"", "/*", "*/", "/* */ ", "//", "#", "# ", "<", "<a ", "<a b=", "<!--", "-->", "<!", "&", "&a", "&amp;",
        "<style>", "</style>", "<script>", "</script>", "<script>`", "{", "}", "{}", "@", "@media ", ":", ";", "a:", "$", "${", "$a", "(", "[", "- ",
        "= ", "0", ".", "-1", "1e", "a", "a ", "if ", "\t", "\xc5\xbc", "*", "*a* ", "[a](", "```",
    };
    for (size_t i = 0; i < sizeof units / sizeof units[0]; i++) {
        scan_a_megabyte_of(units[i]);
    }
}

int main(void) {
    test_c();
    test_c_comments_run_over_lines();
    test_c_preprocessor();
    test_go();
    test_python();
    test_javascript_and_json();
    test_shell();
    test_settings_files();
    test_html();
    test_html_runs_over_lines();
    test_html_holds_css_and_javascript();
    test_css();
    test_css_runs_over_lines();
    test_markdown_is_colours();
    test_plain_text_has_no_colours();
    test_the_language_a_name_says();
    test_every_language_has_a_name();
    test_the_tables_lists_are_in_order();
    test_spans_past_the_room_are_left_out();
    test_hostile_lines_take_one_pass();
    return CHECKS_DONE();
}
