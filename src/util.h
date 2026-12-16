// Growing text buffer, per-file scratch memory, and the few system calls that differ on Windows.
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct { char *data; size_t len, cap; } Buf;
void buf_add(Buf *b, const char *text, size_t len);
void buf_str(Buf *b, const char *text);
void buf_csv(Buf *b, const char *text); // one CSV field, quoted when needed

// Scratch strings that live until arena_free(): used while one file is processed.
typedef struct ArenaBlock ArenaBlock;
typedef struct { ArenaBlock *head; } Arena;
char *arena_alloc(Arena *a, size_t size);
char *arena_text(Arena *a, const char *text, size_t len);
char *arena_join(Arena *a, const char *left, const char *sep, const char *right);
void arena_free(Arena *a);

void *must_realloc(void *p, size_t size); // exits when out of memory
char *path_join(const char *dir, const char *name);
bool has_suffix(const char *text, const char *suffix);

// All paths are UTF-8. On failure the functions return false and errno says why.
typedef struct { char *name; bool is_dir, is_link; } Entry;
typedef struct { Entry *items; size_t len; } Entries;
bool list_dir(const char *path, Entries *out); // sorted by name, without . and ..
void free_entries(Entries *e);
bool is_dir(const char *path); // follows links
char *absolute_path(const char *path);
bool read_file(const char *path, size_t max, char **data, size_t *len); // EFBIG when larger than max
bool write_file(const char *path, const Buf *content);
bool remove_file(const char *path);
bool make_dirs(const char *path);
int cpu_count(void);
double now_seconds(void);
char **utf8_args(int argc, char **argv);
