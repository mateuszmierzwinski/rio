#include "syntax.h"

#include <stddef.h>
#include <string.h>
#include <strings.h>

#include "syn_code.h"
#include "syn_scan.h"

/* A language: its name, and what reads it: the engine with a table, or a scanner of its own; neither for plain text. */
struct language {
    const char *name;
    const struct syn_code_table *table;
    uint32_t (*scan)(const char *text, uint32_t n, uint32_t state, struct syn_sink *sink);
};

static const struct language languages[LANGUAGES] = {
    [LANG_PLAIN] = {"Plain text", NULL, NULL},
    [LANG_MARKDOWN] = {"Markdown", NULL, syn_markdown_scan},
    [LANG_HTML] = {"HTML", NULL, syn_html_scan},
    [LANG_CSS] = {"CSS", NULL, syn_css_scan},
    [LANG_JAVASCRIPT] = {"JavaScript", &syn_table_javascript, NULL},
    [LANG_JSON] = {"JSON", &syn_table_json, NULL},
    [LANG_C] = {"C / C++", &syn_table_c, NULL},
    [LANG_GO] = {"Go", &syn_table_go, NULL},
    [LANG_PYTHON] = {"Python", &syn_table_python, NULL},
    [LANG_SHELL] = {"Shell", &syn_table_shell, NULL},
    [LANG_CONF] = {"Settings (key = value)", &syn_table_conf, NULL},
};

/* A file name's ending (a hidden file's whole name is its ending) and its language. */
static const struct {
    const char *name;
    enum syn_language language;
} language_of[] = {
    {".md", LANG_MARKDOWN},   {".markdown", LANG_MARKDOWN}, {".html", LANG_HTML},   {".htm", LANG_HTML},     {".xhtml", LANG_HTML},
    {".xml", LANG_HTML},      {".svg", LANG_HTML},          {".css", LANG_CSS},     {".js", LANG_JAVASCRIPT}, {".mjs", LANG_JAVASCRIPT},
    {".cjs", LANG_JAVASCRIPT}, {".jsx", LANG_JAVASCRIPT},   {".json", LANG_JSON},   {".c", LANG_C},          {".h", LANG_C},
    {".cc", LANG_C},          {".cpp", LANG_C},             {".cxx", LANG_C},       {".hh", LANG_C},         {".hpp", LANG_C},
    {".hxx", LANG_C},         {".go", LANG_GO},             {".py", LANG_PYTHON},   {".sh", LANG_SHELL},     {".bash", LANG_SHELL},
    {".zsh", LANG_SHELL},     {".bashrc", LANG_SHELL},      {".profile", LANG_SHELL}, {".conf", LANG_CONF},  {".ini", LANG_CONF},
    {".toml", LANG_CONF},     {".yaml", LANG_CONF},         {".yml", LANG_CONF},    {".cfg", LANG_CONF},     {".properties", LANG_CONF},
    {".env", LANG_CONF},
};

struct syn_line syn_scan(enum syn_language language, const char *text, uint32_t n, uint32_t state, struct span *span, uint32_t room) {
    const struct language *l = &languages[(uint32_t)language < LANGUAGES ? language : LANG_PLAIN];
    struct syn_sink sink = {.span = span, .room = room, .ground = SYN_TEXT};
    uint32_t after = SYN_START;
    if (l->table != NULL) {
        after = syn_code_scan(l->table, text, n, state, &sink);
    } else if (l->scan != NULL) {
        after = l->scan(text, n, state, &sink);
    }
    return (struct syn_line){.spans = sink.count, .state = after, .ground = sink.ground};
}

const char *syn_language_name(enum syn_language language) {
    return languages[(uint32_t)language < LANGUAGES ? language : LANG_PLAIN].name;
}

enum syn_language syn_language_of_name(const char *path) {
    const char *slash = strrchr(path, '/'), *leaf = slash != NULL ? slash + 1 : path;
    const char *dot = strrchr(leaf, '.');
    for (size_t i = 0; dot != NULL && i < sizeof language_of / sizeof language_of[0]; i++) {
        if (strcasecmp(dot, language_of[i].name) == 0) {
            return language_of[i].language;
        }
    }
    return LANG_PLAIN;
}
