// Finds the import statements of one source file.
#pragma once
#include "tree_sitter/api.h"
#include "util.h"

typedef enum { JAVA, SCALA, KOTLIN, PYTHON, JAVASCRIPT, TYPESCRIPT, TSX, GO, CSHARP, RUST, RUBY, PHP, C, CPP,
               VUE, SVELTE, LANG_COUNT } Lang;

typedef struct {
    int imports;
    int errors;           // places the parser could not understand
    uint32_t error_line;  // the first one
    bool timed_out;
} Extracted;

void extract_init(void);
int lang_of(const char *file_name); // -1 when we do not handle the file
const char *lang_name(Lang lang);   // value of the CSV's language column

// Appends one CSV row per import to `rows`. `src` must be UTF-8.
Extracted extract_imports(TSParser *parser, Lang lang, const char *src, uint32_t len, const char *file, Buf *rows);
