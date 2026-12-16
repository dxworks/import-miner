// Import rules per language, on top of tree-sitter syntax trees.
// The rules started from extract_imports.c of codebase-memory-mcp (MIT, see vendor/LICENSE-codebase-memory-mcp).
#include "extract.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PARSE_SECONDS 60 // per file; a normal file takes milliseconds

typedef struct {
    const char *src, *file;
    Lang lang;
    Arena arena;
    Buf *rows;
    Extracted result;
    TSParser *parser;
    uint32_t len;
} Ctx;

// ---- tree helpers ----

static const char *type(TSNode n) { return ts_node_is_null(n) ? "" : ts_node_type(n); }
static bool is(TSNode n, const char *t) { return !strcmp(type(n), t); }
static TSNode field(TSNode n, const char *name) { return ts_node_child_by_field_name(n, name, (uint32_t)strlen(name)); }
static bool missing(TSNode n) { return ts_node_is_null(n); }

static char *text(Ctx *c, TSNode n) {
    if (missing(n)) return "";
    uint32_t start = ts_node_start_byte(n);
    return arena_text(&c->arena, c->src + start, ts_node_end_byte(n) - start);
}

// A dotted name without the white space, comments and backticks it may contain.
static char *name(Ctx *c, TSNode n) {
    char *s = text(c, n), *w = s;
    for (char *r = s; *r;) {
        if (r[0] == '/' && r[1] == '*') { char *end = strstr(r + 2, "*/"); r = end ? end + 2 : r + strlen(r); }
        else if (r[0] == '/' && r[1] == '/') r += strcspn(r, "\n");
        else if (isspace((unsigned char)*r) || *r == '`') r++;
        else *w++ = *r++;
    }
    *w = 0;
    return s;
}

static TSNode child_of_type(TSNode n, const char *t) {
    for (uint32_t i = 0, count = ts_node_child_count(n); i < count; i++) {
        TSNode child = ts_node_child(n, i);
        if (is(child, t)) return child;
    }
    return (TSNode){0};
}
static bool has(TSNode n, const char *t) { return !missing(child_of_type(n, t)); }

// Content of a string literal; NULL when it is not a string or has computed parts.
static char *literal(Ctx *c, TSNode n) {
    if (!strstr(type(n), "string")) return NULL;
    uint32_t start = 0, end = 0;
    for (uint32_t i = 0, count = ts_node_named_child_count(n); i < count; i++) {
        TSNode part = ts_node_named_child(n, i);
        const char *t = type(part);
        if (!strcmp(t, "string_start") || !strcmp(t, "string_end")) {
            if (strpbrk(text(c, part), "fF")) return NULL;
            continue;
        }
        if (!strstr(t, "content") && !strstr(t, "fragment") && strcmp(t, "escape_sequence")) return NULL;
        if (!end) start = ts_node_start_byte(part);
        end = ts_node_end_byte(part);
    }
    return end > start ? arena_text(&c->arena, c->src + start, end - start) : NULL;
}

static TSNode first_argument(TSNode call) {
    TSNode args = field(call, "arguments");
    for (uint32_t i = 0, count = missing(args) ? 0 : ts_node_named_child_count(args); i < count; i++)
        if (!is(ts_node_named_child(args, i), "comment")) return ts_node_named_child(args, i);
    return (TSNode){0};
}

static void emit(Ctx *c, TSNode at, const char *import, const char *kind, const char *names) {
    if (!import || !*import) return;
    char line[16];
    snprintf(line, sizeof line, ",%u\n", ts_node_start_point(at).row + 1);
    buf_csv(c->rows, c->file);
    buf_str(c->rows, ",");
    buf_str(c->rows, lang_name(c->lang));
    buf_str(c->rows, ",");
    buf_csv(c->rows, import);
    buf_str(c->rows, ",");
    buf_str(c->rows, kind);
    buf_str(c->rows, ",");
    buf_csv(c->rows, names);
    buf_str(c->rows, line);
    c->result.imports++;
}

static char *add_name(Ctx *c, char *names, const char *more) { return arena_join(&c->arena, names, ";", more); }

// ---- Java, Kotlin, Scala ----

static void java_import(Ctx *c, TSNode n) {
    TSNode path = child_of_type(n, "scoped_identifier");
    if (missing(path)) path = child_of_type(n, "identifier");
    bool all = has(n, "asterisk");
    char *raw = text(c, path);
    if (!strncmp(raw, "module ", 7)) { // import module java.base;  (Java 25, unknown to the grammar)
        emit(c, n, raw + 7, "wildcard", "*");
        return;
    }
    emit(c, n, name(c, path), has(n, "static") ? "static" : all ? "wildcard" : "normal", all ? "*" : "");
}

static void kotlin_import(Ctx *c, TSNode n) {
    bool all = has(n, "wildcard_import");
    emit(c, n, name(c, child_of_type(n, "identifier")), all ? "wildcard" : "normal", all ? "*" : "");
}

static void scala_emit(Ctx *c, TSNode at, const char *path, bool all, bool export) {
    emit(c, at, path, export ? "re-export" : all ? "wildcard" : "normal", all ? "*" : "");
}

// import a.b.{C, D => E, _}, x.y.Z : one row per imported name
static void scala_import(Ctx *c, TSNode n) {
    bool export = is(n, "export_declaration");
    char *path = "";
    bool done = false; // the current path was already written
    TSNode start = n;
    for (uint32_t i = 1, count = ts_node_child_count(n); i < count; i++) {
        TSNode part = ts_node_child(n, i);
        if (is(part, ",")) {
            if (!done) scala_emit(c, start, path, false, export);
            path = "", done = false;
        } else if (is(part, "namespace_wildcard")) {
            scala_emit(c, start, path, true, export);
            done = true;
        } else if (is(part, "namespace_selectors")) {
            for (uint32_t j = 0, names = ts_node_named_child_count(part); j < names; j++) {
                TSNode item = ts_node_named_child(part, j);
                if (strstr(type(item), "comment")) continue;
                TSNode alias = field(item, "alias");
                if (!missing(alias) && is(alias, "wildcard")) continue; // {A => _} hides A
                bool all = is(item, "namespace_wildcard") || is(item, "type_identifier"); // {given T}
                char *last = all ? "" : name(c, missing(alias) ? item : field(item, "name"));
                scala_emit(c, item, arena_join(&c->arena, path, ".", last), all, export);
            }
            done = true;
        } else if (ts_node_is_named(part) && !strstr(type(part), "comment")) {
            if (!*path) start = part;
            TSNode renamed = field(part, "name"); // import a.B as C
            path = arena_join(&c->arena, path, ".", name(c, missing(renamed) ? part : renamed));
        }
    }
    if (!done) scala_emit(c, start, path, false, export);
}

// ---- Python ----

static char *python_name(Ctx *c, TSNode n) { return name(c, is(n, "aliased_import") ? field(n, "name") : n); }

static void python_import(Ctx *c, TSNode n) {
    for (uint32_t i = 0, count = ts_node_named_child_count(n); i < count; i++) {
        TSNode item = ts_node_named_child(n, i);
        if (is(item, "dotted_name") || is(item, "aliased_import")) emit(c, item, python_name(c, item), "normal", "");
    }
}

static void python_from(Ctx *c, TSNode n) {
    TSNode module = field(n, "module_name");
    bool all = has(n, "wildcard_import");
    char *names = all ? "*" : "";
    for (uint32_t i = 0, count = ts_node_named_child_count(n); i < count; i++) {
        TSNode item = ts_node_named_child(n, i);
        if (!missing(module) && ts_node_eq(item, module)) continue;
        if (is(item, "dotted_name") || is(item, "aliased_import")) names = add_name(c, names, python_name(c, item));
    }
    emit(c, n, missing(module) ? "__future__" : name(c, module), all ? "wildcard" : "normal", names);
}

static void python_call(Ctx *c, TSNode n) {
    TSNode function = field(n, "function");
    if (!is(function, "identifier") && !is(function, "attribute")) return;
    char *f = text(c, function);
    if (strcmp(f, "__import__") && strcmp(f, "import_module") && strcmp(f, "importlib.import_module")) return;
    emit(c, n, literal(c, first_argument(n)), "dynamic", "");
}

// ---- JavaScript, TypeScript ----

// {a, b as c} -> "a;b". Clears *only_types when a name is imported without `type`.
static char *js_names(Ctx *c, TSNode list, char *names, bool *only_types) {
    for (uint32_t i = 0, count = ts_node_named_child_count(list); i < count; i++) {
        TSNode item = ts_node_named_child(list, i), exported = field(item, "name");
        if (missing(exported)) continue; // a comment
        if (!has(item, "type") && !has(item, "typeof")) *only_types = false;
        names = add_name(c, names, is(exported, "string") ? literal(c, exported) : text(c, exported));
    }
    return names;
}

static void js_import(Ctx *c, TSNode n) {
    TSNode require = child_of_type(n, "import_require_clause"); // import x = require('y')
    char *from = literal(c, field(missing(require) ? n : require, "source"));
    TSNode clause = child_of_type(n, "import_clause");
    char *names = "";
    bool only_types = !missing(clause), all = false;
    for (uint32_t i = 0, count = missing(clause) ? 0 : ts_node_named_child_count(clause); i < count; i++) {
        TSNode part = ts_node_named_child(clause, i);
        if (is(part, "named_imports")) { names = js_names(c, part, names, &only_types); continue; }
        if (is(part, "identifier")) names = add_name(c, names, "default");
        if (is(part, "namespace_import")) { names = add_name(c, names, "*"); all = true; }
        if (!is(part, "comment")) only_types = false;
    }
    if (!*names) only_types = false; // import {} from 'x' still loads x
    bool type_only = has(n, "type") || has(n, "typeof") || only_types;
    emit(c, n, from, type_only ? "type" : all ? "wildcard" : "normal", names);
}

static void js_export(Ctx *c, TSNode n) {
    char *from = literal(c, field(n, "source"));
    TSNode clause = child_of_type(n, "export_clause");
    bool ignored;
    emit(c, n, from, "re-export", missing(clause) ? "*" : js_names(c, clause, "", &ignored));
}

// `typeof import('x')` and `import('x').T` in a type annotation load nothing at run time.
static bool js_in_type(TSNode n) {
    for (TSNode p = ts_node_parent(n); !missing(p); p = ts_node_parent(p)) {
        const char *t = type(p);
        if (!strncmp(t, "type_", 5) || strstr(t, "_type") || !strcmp(t, "extends_clause")) return true;
        if (strcmp(t, "member_expression") && strcmp(t, "subscript_expression") && strncmp(t, "nested_", 7)) return false;
    }
    return false;
}

static void js_call(Ctx *c, TSNode n) {
    TSNode function = field(n, "function"), argument = first_argument(n);
    if (is(function, "import")) {
        emit(c, n, literal(c, argument), js_in_type(n) ? "type" : "dynamic", "");
        return;
    }
    if (is(function, "member_expression")) {
        if (!strcmp(text(c, function), "require.resolve")) emit(c, n, literal(c, argument), "dynamic", "");
        return;
    }
    if (!is(function, "identifier") || strcmp(text(c, function), "require")) return;

    char *names = "";
    TSNode parent = ts_node_parent(n);
    TSNode target = is(parent, "variable_declarator") ? field(parent, "name") : (TSNode){0};
    if (is(parent, "member_expression")) names = text(c, field(parent, "property")); // require('x').a
    if (is(target, "object_pattern")) {                                              // const {a, b: c} = require('x')
        for (uint32_t i = 0, count = ts_node_named_child_count(target); i < count; i++) {
            TSNode item = ts_node_named_child(target, i);
            if (is(item, "pair_pattern")) item = field(item, "key");
            if (is(item, "object_assignment_pattern")) item = field(item, "left");
            if (!is(item, "comment") && !is(item, "rest_pattern")) names = add_name(c, names, text(c, item));
        }
    }
    emit(c, n, literal(c, argument), "normal", names);
}

// ---- Go ----

static void go_import(Ctx *c, TSNode n) {
    bool all = is(field(n, "name"), "dot");
    emit(c, n, literal(c, field(n, "path")), all ? "wildcard" : "normal", all ? "*" : "");
}

// ---- C# ----

static void csharp_using(Ctx *c, TSNode n) {
    TSNode alias = field(n, "name"), target = {0};
    for (uint32_t i = 0, count = ts_node_named_child_count(n); i < count; i++) {
        TSNode child = ts_node_named_child(n, i);
        if (!is(child, "comment") && strncmp(type(child), "preproc", 7) && (missing(alias) || !ts_node_eq(child, alias))) target = child;
    }
    char *path = name(c, target);
    if (!strncmp(path, "global::", 8)) path += 8;
    path[strcspn(path, "<(")] = 0; // using X = A.B<int>: only A.B is imported; a tuple alias imports nothing
    bool all = has(n, "static"); // using static A.B: all static members of A.B
    emit(c, n, path, all ? "static" : "normal", all ? "*" : "");
}

// ---- Rust ----

static void rust_use(Ctx *c, TSNode n, const char *prefix, bool export) {
    if (missing(n) || strstr(type(n), "comment")) return;
    if (is(n, "use_list")) {
        for (uint32_t i = 0, count = ts_node_named_child_count(n); i < count; i++)
            rust_use(c, ts_node_named_child(n, i), prefix, export);
        return;
    }
    bool all = is(n, "use_wildcard"), list = is(n, "scoped_use_list");
    TSNode path = list || is(n, "use_as_clause") ? field(n, "path") : all ? ts_node_named_child(n, 0) : n;
    char *full = name(c, path);
    if (!strncmp(full, "::", 2)) full += 2;
    full = *prefix && !strcmp(full, "self") ? arena_join(&c->arena, prefix, "", "") // a::{self} is a
                                            : arena_join(&c->arena, prefix, "::", full);
    if (list) rust_use(c, field(n, "list"), full, export);
    else emit(c, n, full, export ? "re-export" : all ? "wildcard" : "normal", all ? "*" : "");
}

static void rust_import(Ctx *c, TSNode n) { rust_use(c, field(n, "argument"), "", has(n, "visibility_modifier")); }

static void rust_extern_crate(Ctx *c, TSNode n) {
    emit(c, n, text(c, field(n, "name")), has(n, "visibility_modifier") ? "re-export" : "normal", "");
}

// The grammar keeps macro bodies as loose words, so a `use ...;` in there is parsed on its own.
static void parse_part(Ctx *c, const char *start, const char *end);

static void rust_macro_use(Ctx *c, TSNode n) {
    const char *start = c->src + ts_node_start_byte(n), *end = c->src + c->len;
    if (!is(ts_node_parent(n), "token_tree")) return;
    for (const char *p = start; p < end && *p != '$'; p++) // $name: a placeholder, not a real path
        if (*p == ';') { parse_part(c, start, p + 1); return; }
}

// ---- Ruby ----

static void ruby_call(Ctx *c, TSNode n) {
    TSNode receiver = field(n, "receiver");
    if (!missing(receiver) && strcmp(text(c, receiver), "Kernel")) return;
    char *method = text(c, field(n, "method"));
    TSNode args = field(n, "arguments");
    if (missing(args)) return;
    if (!strcmp(method, "require") || !strcmp(method, "load"))
        emit(c, n, literal(c, ts_node_named_child(args, 0)), "normal", "");
    else if (!strcmp(method, "require_relative"))
        emit(c, n, literal(c, ts_node_named_child(args, 0)), "relative", "");
    else if (!strcmp(method, "autoload"))
        emit(c, n, literal(c, ts_node_named_child(args, 1)), "dynamic", "");
}

// ---- PHP ----

// use A\B, C\D;   use A\{B, function c};   use function A\f;
static void php_use(Ctx *c, TSNode n) {
    TSNode group = field(n, "body"), list = missing(group) ? n : group;
    char *prefix = missing(group) ? "" : name(c, child_of_type(n, "namespace_name"));
    bool member = has(n, "function") || has(n, "const");
    for (uint32_t i = 0, count = ts_node_named_child_count(list); i < count; i++) {
        TSNode item = ts_node_named_child(list, i);
        if (!is(item, "namespace_use_clause")) continue;
        TSNode target = child_of_type(item, "qualified_name");
        if (missing(target)) target = child_of_type(item, "name");
        char *path = arena_join(&c->arena, prefix, "\\", name(c, target));
        if (*path == '\\') path++;
        emit(c, item, path, member || has(item, "function") || has(item, "const") ? "static" : "normal", "");
    }
}

static void php_include(Ctx *c, TSNode n) {
    TSNode path = ts_node_named_child(n, 0);
    while (is(path, "parenthesized_expression")) path = ts_node_named_child(path, 0);
    char *file = NULL;
    if (is(path, "binary_expression") && !strcmp(text(c, field(path, "left")), "__DIR__")) {
        file = literal(c, field(path, "right")); // __DIR__ . '/x.php' -> ./x.php
        if (file) file = arena_join(&c->arena, ".", "", file);
    } else {
        file = literal(c, path);
    }
    emit(c, n, file, "relative", "");
}

// ---- C, C++ ----

static void c_include(Ctx *c, TSNode n) {
    TSNode path = field(n, "path");
    char *file = text(c, path);
    size_t len = strlen(file);
    if (is(path, "system_lib_string") && len > 2) emit(c, n, arena_text(&c->arena, file + 1, len - 2), "system", "");
    else if (is(path, "string_literal")) emit(c, n, literal(c, path), "relative", "");
}

// #include_next and #import, which the grammars keep as plain directives
static void c_directive(Ctx *c, TSNode n) {
    char *directive = name(c, field(n, "directive")), *path = text(c, field(n, "argument"));
    if (strcmp(directive, "#include_next") && strcmp(directive, "#import")) return;
    path += strspn(path, " \t");
    size_t len = *path == '<' ? strcspn(path, ">") : *path == '"' ? strcspn(path + 1, "\"") + 1 : 0;
    if (len > 1) emit(c, n, arena_text(&c->arena, path + 1, len - 1), *path == '<' ? "system" : "relative", "");
}

// C++20: import std;   import <vector>;
static void cpp_import(Ctx *c, TSNode n) {
    TSNode header = field(n, "header");
    if (missing(header)) { emit(c, n, name(c, field(n, "name")), "normal", ""); return; }
    char *file = text(c, header);
    size_t len = strlen(file);
    if (len > 2) emit(c, n, arena_text(&c->arena, file + 1, len - 2), *file == '<' ? "system" : "relative", "");
}

// ---- which rule handles which node ----

typedef void Rule(Ctx *, TSNode);
typedef struct { const char *node; Rule *rule; } NodeRule;

#define JS_RULES {{"import_statement", js_import}, {"export_statement", js_export}, {"call_expression", js_call}}

const TSLanguage *tree_sitter_java(void), *tree_sitter_scala(void), *tree_sitter_kotlin(void), *tree_sitter_python(void),
    *tree_sitter_javascript(void), *tree_sitter_typescript(void), *tree_sitter_tsx(void), *tree_sitter_go(void),
    *tree_sitter_c_sharp(void), *tree_sitter_rust(void), *tree_sitter_ruby(void), *tree_sitter_php_only(void),
    *tree_sitter_c(void), *tree_sitter_cpp(void);

static struct {
    const char *name;
    const TSLanguage *(*grammar)(void);
    NodeRule rules[6];
    const TSLanguage *language; // the rest is filled in by extract_init()
    Rule **by_symbol;
} LANGS[LANG_COUNT] = {
    [JAVA] = {"java", tree_sitter_java, {{"import_declaration", java_import}}, 0, 0},
    [SCALA] = {"scala", tree_sitter_scala, {{"import_declaration", scala_import}, {"export_declaration", scala_import}}, 0, 0},
    [KOTLIN] = {"kotlin", tree_sitter_kotlin, {{"import_header", kotlin_import}}, 0, 0},
    [PYTHON] = {"python", tree_sitter_python, {{"import_statement", python_import}, {"import_from_statement", python_from},
                {"future_import_statement", python_from}, {"call", python_call}}, 0, 0},
    [JAVASCRIPT] = {"javascript", tree_sitter_javascript, JS_RULES, 0, 0},
    [TYPESCRIPT] = {"typescript", tree_sitter_typescript, JS_RULES, 0, 0},
    [TSX] = {"typescript", tree_sitter_tsx, JS_RULES, 0, 0},
    [GO] = {"go", tree_sitter_go, {{"import_spec", go_import}}, 0, 0},
    [CSHARP] = {"csharp", tree_sitter_c_sharp, {{"using_directive", csharp_using}}, 0, 0},
    [RUST] = {"rust", tree_sitter_rust, {{"use_declaration", rust_import}, {"extern_crate_declaration", rust_extern_crate}, {"use", rust_macro_use}}, 0, 0},
    [RUBY] = {"ruby", tree_sitter_ruby, {{"call", ruby_call}}, 0, 0},
    [PHP] = {"php", tree_sitter_php_only, {{"namespace_use_declaration", php_use}, {"include_expression", php_include},
             {"include_once_expression", php_include}, {"require_expression", php_include}, {"require_once_expression", php_include}}, 0, 0},
    [C] = {"c", tree_sitter_c, {{"preproc_include", c_include}, {"preproc_call", c_directive}}, 0, 0},
    [CPP] = {"cpp", tree_sitter_cpp, {{"preproc_include", c_include}, {"preproc_call", c_directive}, {"import_declaration", cpp_import}}, 0, 0},
};

static const struct { const char *ext; Lang lang; } EXTENSIONS[] = {
    {".java", JAVA}, {".scala", SCALA}, {".sc", SCALA}, {".sbt", SCALA}, {".kt", KOTLIN}, {".kts", KOTLIN},
    {".py", PYTHON}, {".pyi", PYTHON}, {".pyw", PYTHON},
    {".js", JAVASCRIPT}, {".jsx", JAVASCRIPT}, {".mjs", JAVASCRIPT}, {".cjs", JAVASCRIPT},
    {".ts", TYPESCRIPT}, {".mts", TYPESCRIPT}, {".cts", TYPESCRIPT}, {".tsx", TSX}, {".vue", VUE}, {".svelte", SVELTE},
    {".go", GO}, {".cs", CSHARP}, {".rs", RUST}, {".rb", RUBY}, {".rake", RUBY}, {".ru", RUBY}, {".gemspec", RUBY},
    {".php", PHP}, {".phtml", PHP}, {".c", C}, {".h", C},
    {".cc", CPP}, {".cpp", CPP}, {".cxx", CPP}, {".hh", CPP}, {".hpp", CPP}, {".hxx", CPP}, {".inl", CPP}, {".ipp", CPP}, {".tpp", CPP},
};

int lang_of(const char *file_name) {
    const char *dot = strrchr(file_name, '.');
    if (!dot) return strcmp(file_name, "Rakefile") ? -1 : RUBY;
    for (size_t i = 0; i < sizeof EXTENSIONS / sizeof *EXTENSIONS; i++) {
        const char *e = EXTENSIONS[i].ext, *d = dot;
        while (*e && tolower((unsigned char)*d) == *e) e++, d++;
        if (!*e && !*d) return EXTENSIONS[i].lang;
    }
    return -1;
}

const char *lang_name(Lang lang) { return LANGS[lang].name; }

void extract_init(void) {
    for (int l = 0; l < VUE; l++) {
        const TSLanguage *language = LANGS[l].language = LANGS[l].grammar();
        uint32_t symbols = ts_language_symbol_count(language);
        LANGS[l].by_symbol = must_realloc(NULL, symbols * sizeof(Rule *));
        for (uint32_t s = 0; s < symbols; s++) {
            LANGS[l].by_symbol[s] = NULL;
            for (NodeRule *r = LANGS[l].rules; r->node; r++)
                if (!strcmp(ts_language_symbol_name(language, (TSSymbol)s), r->node)) LANGS[l].by_symbol[s] = r->rule;
        }
    }
}

// ---- parsing ----

typedef struct { const char *src; uint32_t len; } Source;

static const char *read_source(void *payload, uint32_t at, TSPoint point, uint32_t *bytes) {
    (void)point;
    Source *s = payload;
    *bytes = at < s->len ? s->len - at : 0;
    return s->src + (at < s->len ? at : s->len);
}

static bool too_slow(TSParseState *state) { return now_seconds() > *(double *)state->payload; }

static TSTree *parse(Ctx *c, const TSRange *ranges, uint32_t count) {
    Source source = {c->src, c->len};
    double deadline = now_seconds() + PARSE_SECONDS;
    ts_parser_reset(c->parser);
    ts_parser_set_language(c->parser, LANGS[c->lang].language);
    ts_parser_set_included_ranges(c->parser, ranges, count);
    return ts_parser_parse_with_options(c->parser, NULL, (TSInput){&source, read_source, TSInputEncodingUTF8, NULL},
                                        (TSParseOptions){&deadline, too_slow});
}

static void visit(Ctx *c, TSTree *tree) {
    TSTreeCursor cursor = ts_tree_cursor_new(ts_tree_root_node(tree));
    for (bool more = true; more;) {
        TSNode n = ts_tree_cursor_current_node(&cursor);
        TSSymbol symbol = ts_node_symbol(n);
        if (ts_node_is_error(n) || ts_node_is_missing(n)) {
            if (!c->result.errors++) c->result.error_line = ts_node_start_point(n).row + 1;
        } else {
            Rule *rule = LANGS[c->lang].by_symbol[symbol];
            if (rule) rule(c, n);
        }
        more = ts_tree_cursor_goto_first_child(&cursor) || ts_tree_cursor_goto_next_sibling(&cursor);
        while (!more && ts_tree_cursor_goto_parent(&cursor)) more = ts_tree_cursor_goto_next_sibling(&cursor);
    }
    ts_tree_cursor_delete(&cursor);
}

// Finds `what` ignoring case, between p and end.
static const char *find(const char *p, const char *end, const char *what) {
    size_t n = strlen(what);
    for (; p + n <= end; p++) {
        size_t i = 0;
        while (i < n && tolower((unsigned char)p[i]) == what[i]) i++;
        if (i == n) return p;
    }
    return NULL;
}

static TSRange range_between(const char *src, const char *start, const char *end) {
    TSRange r = {{0, 0}, {0, 0}, (uint32_t)(start - src), (uint32_t)(end - src)};
    for (const char *p = src; p < end; p++) {
        if (p == start) r.start_point = r.end_point;
        r.end_point.column++;
        if (*p == '\n') r.end_point = (TSPoint){r.end_point.row + 1, 0};
    }
    if (start == end) r.start_point = r.end_point;
    return r;
}

static void parse_part(Ctx *c, const char *start, const char *end) {
    TSRange range = range_between(c->src, start, end);
    TSTree *tree = parse(c, &range, 1);
    if (tree && !ts_node_has_error(ts_tree_root_node(tree))) visit(c, tree);
    if (tree) ts_tree_delete(tree);
}

// A copy of a file that mixes PHP with HTML where only the PHP is left. Every byte keeps its place, so lines stay right.
static char *php_only(Ctx *c) {
    char *copy = arena_text(&c->arena, c->src, c->len);
    char *end = copy + c->len, *p = copy;
    while (p < end) {
        char *open = (char *)find(p, end, "<?");
        char *code = !open ? end : find(open, end - open > 5 ? open + 5 : end, "<?php") ? open + 5 : open + (open[2] == '=' ? 3 : 2);
        for (; p < code; p++) if (*p != '\n') *p = ' ';
        p = (char *)find(p, end, "?>");
        if (!p) break;
        *p++ = ';';
    }
    return copy;
}

static void run(Ctx *c, const TSRange *ranges, uint32_t count) {
    const char *original = c->src, *end = original + c->len;
    bool php = c->lang == PHP;
    if (php && strncmp(original, "<?", 2) && strncmp(original, "\xEF\xBB\xBF<?", 5)) c->src = php_only(c); // starts with HTML
    TSTree *tree = parse(c, ranges, count);
    if (php && c->src == original && (!tree || ts_node_has_error(ts_tree_root_node(tree))) && find(original, end, "?>")) {
        // HTML further down, or just a "?>" in a string: then the first parse was the right one.
        c->src = php_only(c);
        TSTree *mixed = parse(c, NULL, 0);
        bool better = mixed && (!tree || !ts_node_has_error(ts_tree_root_node(mixed)));
        TSTree *unused = better ? tree : mixed;
        if (better) tree = mixed;
        else c->src = original;
        if (unused) ts_tree_delete(unused);
    }
    if (!tree) { c->result.timed_out = true; return; }
    visit(c, tree);
    ts_tree_delete(tree);
}

// Vue and Svelte: every <script> block is parsed as JavaScript or TypeScript.
static void run_scripts(Ctx *c) {
    const char *end = c->src + c->len;
    for (const char *p = c->src; (p = find(p, end, "<script"));) {
        const char *open = find(p, end, ">"), *lang = open ? find(p, open, "lang=") : NULL;
        if (!open) return;
        const char *close = find(open, end, "</script");
        if (!close) close = end;
        if (open[-1] != '/') {
            c->lang = !lang ? JAVASCRIPT : find(lang, open, "tsx") ? TSX : find(lang, open, "ts") ? TYPESCRIPT : JAVASCRIPT;
            TSRange range = range_between(c->src, open + 1, close);
            run(c, &range, 1);
        }
        p = open[-1] == '/' ? open : close;
    }
}

Extracted extract_imports(TSParser *parser, Lang lang, const char *src, uint32_t len, const char *file, Buf *rows) {
    Ctx c = {.src = src, .file = file, .lang = lang, .rows = rows, .parser = parser, .len = len};
    if (lang == VUE || lang == SVELTE) run_scripts(&c);
    else if (lang != PHP || find(src, src + len, "<?")) run(&c, NULL, 0);
    arena_free(&c.arena);
    return c.result;
}
