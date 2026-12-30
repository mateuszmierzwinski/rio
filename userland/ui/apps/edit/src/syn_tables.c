/* The languages the engine (syn_code.h) reads, each as its table. The lists
 * are in strcmp's order: the engine searches them by halves (syntax_test
 * checks the order). */
#include "syn_code.h"

#define COUNT(list) ((uint32_t)(sizeof(list) / sizeof((list)[0])))

static const char *const c_keywords[] = {
    "_Alignas", "_Alignof", "_Atomic", "_Generic", "_Noreturn", "_Static_assert", "_Thread_local", "alignas",
    "alignof", "asm", "auto", "break", "case", "catch", "class", "co_await", "co_return", "co_yield", "concept",
    "const", "const_cast", "consteval", "constexpr", "constinit", "continue", "decltype", "default", "delete",
    "do", "dynamic_cast", "else", "enum", "explicit", "export", "extern", "final", "for", "friend", "goto",
    "if", "inline", "mutable", "namespace", "new", "noexcept", "operator", "override", "private", "protected",
    "public", "register", "reinterpret_cast", "requires", "restrict", "return", "sizeof", "static", "static_assert",
    "static_cast", "struct", "switch", "template", "this", "thread_local", "throw", "try", "typedef", "typeid",
    "typename", "union", "using", "virtual", "volatile", "while",
};

static const char *const c_types[] = {
    "FILE", "NULL", "_Bool", "bool", "char", "char16_t", "char32_t", "char8_t", "double", "false", "float",
    "int", "int16_t", "int32_t", "int64_t", "int8_t", "intptr_t", "long", "nullptr", "ptrdiff_t", "short",
    "signed", "size_t", "ssize_t", "true", "uint16_t", "uint32_t", "uint64_t", "uint8_t", "uintptr_t", "unsigned",
    "void", "wchar_t",
};

static const char *const go_keywords[] = {
    "break", "case", "chan", "const", "continue", "default", "defer", "else", "fallthrough", "for", "func",
    "go", "goto", "if", "import", "interface", "map", "package", "range", "return", "select", "struct", "switch",
    "type", "var",
};

static const char *const go_types[] = {
    "any", "append", "bool", "byte", "cap", "clear", "close", "complex", "complex128", "complex64", "copy",
    "delete", "error", "false", "float32", "float64", "imag", "int", "int16", "int32", "int64", "int8", "iota",
    "len", "make", "max", "min", "new", "nil", "panic", "print", "println", "real", "recover", "rune", "string",
    "true", "uint", "uint16", "uint32", "uint64", "uint8", "uintptr",
};

static const char *const js_keywords[] = {
    "async", "await", "break", "case", "catch", "class", "const", "continue", "debugger", "default", "delete",
    "do", "else", "export", "extends", "finally", "for", "from", "function", "get", "if", "import", "in",
    "instanceof", "let", "new", "of", "return", "set", "static", "super", "switch", "this", "throw", "try",
    "typeof", "var", "void", "while", "with", "yield",
};

static const char *const js_types[] = {
    "Array", "Boolean", "Date", "Error", "Infinity", "JSON", "Map", "Math", "NaN", "Number", "Object", "Promise",
    "RegExp", "Set", "String", "Symbol", "console", "document", "false", "globalThis", "null", "true", "undefined",
    "window",
};

static const char *const json_keywords[] = {
    "false", "null", "true",
};

static const char *const python_keywords[] = {
    "and", "as", "assert", "async", "await", "break", "case", "class", "continue", "def", "del", "elif",
    "else", "except", "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "match",
    "nonlocal", "not", "or", "pass", "raise", "return", "try", "while", "with", "yield",
};

static const char *const python_types[] = {
    "False", "None", "True", "bool", "bytes", "dict", "float", "int", "len", "list", "object", "print", "range",
    "self", "set", "str", "tuple", "type",
};

static const char *const shell_keywords[] = {
    "break", "case", "continue", "do", "done", "elif", "else", "esac", "eval", "exec", "exit", "export",
    "fi", "for", "function", "if", "in", "local", "readonly", "return", "select", "set", "shift", "source",
    "then", "trap", "unset", "until", "while",
};

static const char *const shell_types[] = {
    "cd", "echo", "false", "printf", "read", "test", "true",
};

static const char *const conf_keywords[] = {
    "False", "No", "None", "Off", "On", "True", "Yes", "false", "no", "none", "null", "off", "on", "true",
    "yes",
};

/* C and C++, sources and headers. */
const struct syn_code_table syn_table_c = {
    .keywords = c_keywords, .keyword_count = COUNT(c_keywords), .types = c_types, .type_count = COUNT(c_types),
    .line_comment = "//", .block_open = "/*", .block_close = "*/", .quotes = "\"'", .preprocessor = true,
};

/* Go: a backtick's string is raw and runs over lines. */
const struct syn_code_table syn_table_go = {
    .keywords = go_keywords, .keyword_count = COUNT(go_keywords), .types = go_types, .type_count = COUNT(go_types),
    .line_comment = "//", .block_open = "/*", .block_close = "*/", .quotes = "\"'`", .raw_quotes = "`",
    .multiline_quotes = "`",
};

/* JavaScript: a template literal runs over lines, and is one string whatever it holds. */
const struct syn_code_table syn_table_javascript = {
    .keywords = js_keywords, .keyword_count = COUNT(js_keywords), .types = js_types, .type_count = COUNT(js_types),
    .line_comment = "//", .block_open = "/*", .block_close = "*/", .quotes = "\"'`", .multiline_quotes = "`",
    .word_extra = "$",
};

const struct syn_code_table syn_table_json = {
    .keywords = json_keywords, .keyword_count = COUNT(json_keywords), .quotes = "\"", .string_keys = true,
};

const struct syn_code_table syn_table_python = {
    .keywords = python_keywords, .keyword_count = COUNT(python_keywords), .types = python_types,
    .type_count = COUNT(python_types), .line_comment = "#", .quotes = "\"'", .triple_quotes = true,
};

/* A shell: every quote's string runs over lines, a single quote's is raw, '#' is a comment only after a blank. */
const struct syn_code_table syn_table_shell = {
    .keywords = shell_keywords, .keyword_count = COUNT(shell_keywords), .types = shell_types,
    .type_count = COUNT(shell_types), .line_comment = "#", .quotes = "\"'`", .raw_quotes = "'",
    .multiline_quotes = "\"'`", .comment_after_blank = true, .dollar_variables = true,
};

/* "key = value" and "# comment": .conf, .ini, .toml, .yaml. */
const struct syn_code_table syn_table_conf = {
    .keywords = conf_keywords, .keyword_count = COUNT(conf_keywords), .line_comment = "#", .line_start_comment = ';',
    .quotes = "\"'", .comment_after_blank = true, .keys = true,
};
