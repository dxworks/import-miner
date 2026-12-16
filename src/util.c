#include "util.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#include <shellapi.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif

void *must_realloc(void *p, size_t size) {
    p = realloc(p, size ? size : 1);
    if (!p) { fputs("import-miner: out of memory\n", stderr); exit(1); }
    return p;
}

void buf_add(Buf *b, const char *text, size_t len) {
    if (!len) return;
    if (b->len + len > b->cap) {
        b->cap = (b->len + len) * 2;
        b->data = must_realloc(b->data, b->cap);
    }
    memcpy(b->data + b->len, text, len);
    b->len += len;
}

void buf_str(Buf *b, const char *text) { buf_add(b, text, strlen(text)); }

void buf_csv(Buf *b, const char *text) {
    if (!strpbrk(text, ",\"\r\n")) { buf_str(b, text); return; }
    buf_str(b, "\"");
    for (; *text; text++) {
        if (*text == '"') buf_str(b, "\"");
        buf_add(b, text, 1);
    }
    buf_str(b, "\"");
}

struct ArenaBlock { ArenaBlock *next; char data[]; };

char *arena_alloc(Arena *a, size_t size) {
    ArenaBlock *block = must_realloc(NULL, sizeof *block + size);
    block->next = a->head;
    a->head = block;
    return block->data;
}

char *arena_text(Arena *a, const char *text, size_t len) {
    char *copy = arena_alloc(a, len + 1);
    memcpy(copy, text, len);
    copy[len] = 0;
    return copy;
}

char *arena_join(Arena *a, const char *left, const char *sep, const char *right) {
    if (!*left || !*right) sep = "";
    size_t size = strlen(left) + strlen(sep) + strlen(right) + 1;
    char *out = arena_alloc(a, size);
    snprintf(out, size, "%s%s%s", left, sep, right);
    return out;
}

void arena_free(Arena *a) {
    while (a->head) { ArenaBlock *next = a->head->next; free(a->head); a->head = next; }
}

char *path_join(const char *dir, const char *name) {
    size_t size = strlen(dir) + strlen(name) + 2;
    char *out = must_realloc(NULL, size);
    snprintf(out, size, *dir ? "%s/%s" : "%s%s", dir, name);
    return out;
}

bool has_suffix(const char *text, const char *suffix) {
    size_t n = strlen(text), m = strlen(suffix);
    return n >= m && !strcmp(text + n - m, suffix);
}

static int by_name(const void *a, const void *b) { return strcmp(((Entry *)a)->name, ((Entry *)b)->name); }

static void add_entry(Entries *e, size_t *cap, char *name, bool dir, bool link) {
    if (!strcmp(name, ".") || !strcmp(name, "..")) { free(name); return; }
    if (e->len == *cap) { *cap = *cap ? *cap * 2 : 32; e->items = must_realloc(e->items, *cap * sizeof *e->items); }
    e->items[e->len++] = (Entry){name, dir, link};
}

void free_entries(Entries *e) {
    for (size_t i = 0; i < e->len; i++) free(e->items[i].name);
    free(e->items);
    *e = (Entries){0};
}

#ifdef _WIN32

// Absolute path with the \\?\ prefix, so that paths over 260 characters work.
static wchar_t *wide_path(const char *path) {
    int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    wchar_t *raw = must_realloc(NULL, n * sizeof *raw);
    MultiByteToWideChar(CP_UTF8, 0, path, -1, raw, n);
    DWORD size = GetFullPathNameW(raw, 0, NULL, NULL);
    wchar_t *full = must_realloc(NULL, (size + 8) * sizeof *full);
    GetFullPathNameW(raw, size, full + 8, NULL);
    free(raw);
    wchar_t *start = full + 8;
    if (!wcsncmp(start, L"\\\\?\\", 4)) { memmove(full, start, (wcslen(start) + 1) * sizeof *full); return full; }
    bool unc = start[0] == L'\\' && start[1] == L'\\';
    const wchar_t *prefix = unc ? L"\\\\?\\UNC" : L"\\\\?\\";
    if (unc) start++; // \\server\share -> \\?\UNC\server\share
    size_t plen = wcslen(prefix);
    memmove(full + plen, start, (wcslen(start) + 1) * sizeof *full);
    memcpy(full, prefix, plen * sizeof *full);
    return full;
}

static char *utf8(const wchar_t *text) {
    int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, NULL, 0, NULL, NULL);
    char *out = must_realloc(NULL, n);
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out, n, NULL, NULL);
    return out;
}

bool list_dir(const char *path, Entries *out) {
    *out = (Entries){0};
    char *pattern = path_join(path, "*");
    wchar_t *wide = wide_path(pattern);
    WIN32_FIND_DATAW found;
    HANDLE h = FindFirstFileW(wide, &found);
    DWORD error = GetLastError();
    free(pattern); free(wide);
    if (h == INVALID_HANDLE_VALUE) { errno = error == ERROR_ACCESS_DENIED ? EACCES : ENOENT; return false; }
    size_t cap = 0;
    do {
        add_entry(out, &cap, utf8(found.cFileName), found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY,
                  (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                      (found.dwReserved0 == IO_REPARSE_TAG_SYMLINK || found.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT));
    } while (FindNextFileW(h, &found));
    FindClose(h);
    qsort(out->items, out->len, sizeof *out->items, by_name);
    return true;
}

bool is_dir(const char *path) {
    wchar_t *wide = wide_path(path);
    DWORD attributes = GetFileAttributesW(wide);
    free(wide);
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

char *absolute_path(const char *path) {
    wchar_t *wide = wide_path(path);
    bool unc = !wcsncmp(wide, L"\\\\?\\UNC", 7);
    if (unc) wide[6] = L'\\';
    char *out = utf8(wide + (unc ? 6 : 4));
    free(wide);
    for (char *p = out; *p; p++) if (*p == '\\') *p = '/';
    return out;
}

static FILE *open_file(const char *path, const char *mode) {
    wchar_t *wide = wide_path(path);
    FILE *f = _wfopen(wide, *mode == 'r' ? L"rb" : L"wb");
    free(wide);
    return f;
}

bool remove_file(const char *path) {
    wchar_t *wide = wide_path(path);
    bool ok = DeleteFileW(wide);
    free(wide);
    return ok;
}

static bool make_dir(const char *path) {
    wchar_t *wide = wide_path(path);
    bool ok = _wmkdir(wide) == 0;
    free(wide);
    return ok;
}

int cpu_count(void) {
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return (int)info.dwNumberOfProcessors;
}

double now_seconds(void) { return GetTickCount64() / 1000.0; }

char **utf8_args(int argc, char **argv) {
    (void)argv;
    int n;
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &n);
    char **out = must_realloc(NULL, (argc + 1) * sizeof *out);
    for (int i = 0; i < argc; i++) out[i] = i < n ? utf8(wide[i]) : "";
    out[argc] = NULL;
    return out;
}

#else

bool list_dir(const char *path, Entries *out) {
    *out = (Entries){0};
    DIR *dir = opendir(path);
    if (!dir) return false;
    size_t cap = 0;
    for (struct dirent *d; (d = readdir(dir));) {
        bool is_directory = d->d_type == DT_DIR, link = d->d_type == DT_LNK;
        if (d->d_type == DT_UNKNOWN) { // some network file systems do not fill it in
            char *full = path_join(path, d->d_name);
            struct stat st;
            if (!lstat(full, &st)) { is_directory = S_ISDIR(st.st_mode); link = S_ISLNK(st.st_mode); }
            free(full);
        }
        add_entry(out, &cap, strdup(d->d_name), is_directory, link);
    }
    closedir(dir);
    qsort(out->items, out->len, sizeof *out->items, by_name);
    return true;
}

bool is_dir(const char *path) {
    struct stat st;
    return !stat(path, &st) && S_ISDIR(st.st_mode);
}

char *absolute_path(const char *path) { return realpath(path, NULL); }
static FILE *open_file(const char *path, const char *mode) { return fopen(path, *mode == 'r' ? "rb" : "wb"); }
bool remove_file(const char *path) { return !unlink(path); }
static bool make_dir(const char *path) { return !mkdir(path, 0777); }
int cpu_count(void) { return (int)sysconf(_SC_NPROCESSORS_ONLN); }
char **utf8_args(int argc, char **argv) { (void)argc; return argv; }

double now_seconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

#endif

bool read_file(const char *path, size_t max, char **data, size_t *len) {
    FILE *f = open_file(path, "r");
    if (!f) return false;
    Buf b = {0};
    size_t got = 0;
    b.cap = 64 << 10;
    b.data = must_realloc(NULL, b.cap);
    while (b.len <= max && (got = fread(b.data + b.len, 1, b.cap - b.len, f)) > 0) {
        b.len += got;
        if (b.len == b.cap) { b.cap *= 4; b.data = must_realloc(b.data, b.cap); }
    }
    int error = ferror(f) ? (errno ? errno : EIO) : b.len > max ? EFBIG : 0;
    fclose(f);
    if (error) { free(b.data); errno = error; return false; }
    *data = b.data;
    *len = b.len;
    return true;
}

bool write_file(const char *path, const Buf *content) {
    FILE *f = open_file(path, "w");
    if (!f) return false;
    bool ok = fwrite(content->data, 1, content->len, f) == content->len;
    return !fclose(f) && ok;
}

bool make_dirs(const char *path) {
    if (is_dir(path)) return true;
    char *parent = must_realloc(NULL, strlen(path) + 1);
    strcpy(parent, path);
    char *cut = NULL;
    for (char *p = parent; *p; p++) if ((*p == '/' || *p == '\\') && p != parent) cut = p;
    bool ok = true;
    if (cut) { *cut = 0; ok = make_dirs(parent); }
    free(parent);
    return ok && (make_dir(path) || is_dir(path));
}
