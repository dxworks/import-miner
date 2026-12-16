// import-miner: writes every import statement of one or more repositories to CSV.
#include "extract.h"
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FILE (64u << 20) // bytes
#define REPORT "import-miner-report.csv"

typedef struct {
    char *path;      // relative to the project
    int lang;
    Buf rows;        // its part of the project's CSV
    Extracted found;
    const char *problem; // NULL when the file was read
    const char *detail;
} File;

typedef struct {
    const char *root;
    File *files;
    size_t len, cap;
    atomic_size_t next;
} Project;

static Buf report;

static void report_row(const char *project, const char *path, const char *problem, const char *detail) {
    const char *fields[] = {project, path, problem, detail};
    for (int i = 0; i < 4; i++) {
        buf_csv(&report, fields[i]);
        buf_str(&report, i < 3 ? "," : "\n");
    }
}

// ---- which folders are skipped ----

// Folders that hold other people's code or build output. Where the name alone could also be a source folder,
// it is skipped only next to the build file that creates it ("next_to", a file name or a suffix starting with '.').
static const struct { const char *dir, *next_to; } SKIP[] = {
    {".git", NULL}, {".hg", NULL}, {".svn", NULL}, {"node_modules", NULL}, {"bower_components", NULL},
    {"site-packages", NULL}, {"__pycache__", NULL}, {".gradle", NULL}, {".venv", NULL}, {".tox", NULL},
    {"vendor", "go.mod"}, {"vendor", "composer.json"}, {"vendor", "Cargo.toml"},
    {"target", "pom.xml"}, {"target", "Cargo.toml"}, {"target", "build.sbt"},
    {"build", "build.gradle"}, {"build", "build.gradle.kts"},
    {"dist", "package.json"}, {"bin", ".csproj"}, {"obj", ".csproj"},
};

static bool skipped(const Entries *siblings, const char *dir) {
    for (size_t i = 0; i < sizeof SKIP / sizeof *SKIP; i++) {
        if (strcmp(dir, SKIP[i].dir)) continue;
        if (!SKIP[i].next_to) return true;
        for (size_t j = 0; j < siblings->len; j++) {
            const char *name = siblings->items[j].name;
            if (*SKIP[i].next_to == '.' ? has_suffix(name, SKIP[i].next_to) : !strcmp(name, SKIP[i].next_to)) return true;
        }
    }
    return false;
}

static void collect(Project *p, const char *project, const char *dir) {
    char *full = path_join(p->root, dir);
    Entries entries;
    if (!list_dir(*dir ? full : p->root, &entries)) report_row(project, dir, "unreadable", strerror(errno));
    for (size_t i = 0; i < entries.len; i++) {
        Entry *e = &entries.items[i];
        if (e->is_link) continue; // the real file is found on its own when it is inside the project
        char *path = path_join(dir, e->name);
        int lang = e->is_dir ? -1 : lang_of(e->name);
        if (e->is_dir && !skipped(&entries, e->name)) {
            collect(p, project, path);
        } else if (e->is_dir && strcmp(e->name, ".git")) {
            report_row(project, path, "skipped_folder", "");
        }
        if (lang < 0) { free(path); continue; }
        if (p->len == p->cap) p->files = must_realloc(p->files, (p->cap = p->cap ? p->cap * 2 : 1024) * sizeof *p->files);
        p->files[p->len++] = (File){.path = path, .lang = lang};
    }
    free_entries(&entries);
    free(full);
}

// ---- one file ----

static bool valid_utf8(const unsigned char *s, size_t len) {
    for (size_t i = 0; i < len;) {
        int more = s[i] < 0x80 ? 0 : s[i] >= 0xC2 && s[i] < 0xE0 ? 1 : (s[i] & 0xF0) == 0xE0 ? 2 : s[i] >= 0xF0 && s[i] < 0xF5 ? 3 : -1;
        if (more < 0 || i + more >= len) return false;
        for (int k = 1; k <= more; k++) if ((s[i + k] & 0xC0) != 0x80) return false;
        i += more + 1;
    }
    return true;
}

static void add_char(Buf *b, uint32_t c) {
    char out[4];
    int n = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    for (int i = n - 1; i > 0; i--, c >>= 6) out[i] = (char)(0x80 | (c & 0x3F));
    out[0] = (char)(n == 1 ? c : (0xF00 >> n & 0xFF) | c);
    buf_add(b, out, n);
}

// Source files that are UTF-16 (with a byte order mark) or Latin-1 become UTF-8.
static void to_utf8(char **data, size_t *len) {
    const unsigned char *s = (unsigned char *)*data;
    bool little = *len >= 2 && s[0] == 0xFF && s[1] == 0xFE, big = *len >= 2 && s[0] == 0xFE && s[1] == 0xFF;
    Buf out = {0};
    if (little || big) {
        for (size_t i = 2; i + 1 < *len; i += 2) {
            uint32_t c = little ? s[i] | s[i + 1] << 8 : s[i] << 8 | s[i + 1];
            if (c >= 0xD800 && c < 0xDC00 && i + 3 < *len) {
                i += 2;
                uint32_t low = little ? s[i] | s[i + 1] << 8 : s[i] << 8 | s[i + 1];
                c = 0x10000 + ((c - 0xD800) << 10) + (low & 0x3FF);
            }
            add_char(&out, c);
        }
    } else if (!valid_utf8(s, *len)) {
        for (size_t i = 0; i < *len; i++) add_char(&out, s[i]);
    } else {
        return;
    }
    free(*data);
    *data = out.data;
    *len = out.len;
}

static void process(const Project *p, File *f, TSParser *parser) {
    char *full = path_join(p->root, f->path), *data;
    size_t len;
    bool ok = read_file(full, MAX_FILE, &data, &len);
    int error = errno;
    free(full);
    if (!ok) {
        f->problem = error == EFBIG ? "too_large" : "unreadable";
        f->detail = error == EFBIG ? "over 64 MB" : strerror(error);
        return;
    }
    to_utf8(&data, &len);
    if (len && memchr(data, 0, len)) f->problem = "binary", f->detail = "not a text file";
    else if (len) f->found = extract_imports(parser, f->lang, data, (uint32_t)len, f->path, &f->rows);
    if (f->found.timed_out) f->problem = "timeout", f->detail = "parsing took too long";
    free(data);
}

static void *worker(void *arg) {
    Project *p = arg;
    TSParser *parser = ts_parser_new();
    for (size_t i; (i = atomic_fetch_add(&p->next, 1)) < p->len;) process(p, &p->files[i], parser);
    ts_parser_delete(parser);
    return NULL;
}

// ---- one project ----

static int by_path(const void *a, const void *b) { return strcmp(((File *)a)->path, ((File *)b)->path); }

static bool mine(const char *root, const char *name, const char *out_dir, int threads) {
    double start = now_seconds();
    Project p = {.root = root};
    collect(&p, name, "");
    if (p.len) qsort(p.files, p.len, sizeof *p.files, by_path);

    pthread_t ids[threads];
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 16 << 20);
    int started = 0;
    while (started < threads && !pthread_create(&ids[started], &attr, worker, &p)) started++;
    if (!started) worker(&p);
    for (int i = 0; i < started; i++) pthread_join(ids[i], NULL);

    Buf csv = {0};
    buf_str(&csv, "file,language,import,kind,names,line\n");
    long imports = 0, failed = 0, partial = 0;
    for (size_t i = 0; i < p.len; i++) {
        File *f = &p.files[i];
        buf_add(&csv, f->rows.data, f->rows.len);
        imports += f->found.imports;
        if (f->problem) {
            failed++;
            report_row(name, f->path, f->problem, f->detail);
        } else if (f->found.errors) {
            char detail[64];
            snprintf(detail, sizeof detail, "%d, first at line %u", f->found.errors, f->found.error_line);
            partial++;
            report_row(name, f->path, "syntax_errors", detail);
        }
        free(f->rows.data);
        free(f->path);
    }
    free(p.files);

    char *file = must_realloc(NULL, strlen(name) + sizeof "-imports.csv");
    sprintf(file, "%s-imports.csv", name);
    char *path = path_join(out_dir, file);
    bool ok = write_file(path, &csv);
    if (!ok) fprintf(stderr, "import-miner: cannot write %s: %s\n", path, strerror(errno));
    printf("%s: %zu files, %ld imports, %ld files not read, %ld with syntax errors, %.1f s\n",
           name, p.len, imports, failed, partial, now_seconds() - start);
    fflush(stdout);
    free(file); free(path); free(csv.data);
    return ok;
}

// Results of an earlier run must not mix with this one.
static void remove_old_results(const char *out_dir) {
    Entries old;
    if (!list_dir(out_dir, &old)) return;
    for (size_t i = 0; i < old.len; i++) {
        if (old.items[i].is_dir || (!has_suffix(old.items[i].name, "-imports.csv") && strcmp(old.items[i].name, REPORT))) continue;
        char *path = path_join(out_dir, old.items[i].name);
        remove_file(path);
        free(path);
    }
    free_entries(&old);
}

int main(int argc, char **argv) {
    argv = utf8_args(argc, argv);
    int threads = argc > 3 ? atoi(argv[3]) : cpu_count();
    if (argc < 3 || argc > 4 || (argc > 3 && threads < 1)) {
        fputs("usage: import-miner <folder with repositories, or one repository> <output folder> [threads]\n", stderr);
        return 2;
    }
    if (threads < 1) threads = 1;
    if (threads > 64) threads = 64;

    char *target = absolute_path(argv[1]);
    if (!target || !is_dir(target)) { fprintf(stderr, "import-miner: not a folder: %s\n", argv[1]); return 1; }
    const char *out_dir = argv[2];
    if (!make_dirs(out_dir)) { fprintf(stderr, "import-miner: cannot create %s\n", out_dir); return 1; }
    remove_old_results(out_dir);

    extract_init();
    buf_str(&report, "project,path,problem,detail\n");
    Entries entries;
    if (!list_dir(target, &entries)) { fprintf(stderr, "import-miner: cannot read %s: %s\n", target, strerror(errno)); return 1; }

    // A repository is one project. Otherwise every visible subfolder is one, or the folder itself when it has none.
    bool ok = true, is_repo = false, found = false;
    for (size_t i = 0; i < entries.len; i++) is_repo |= !strcmp(entries.items[i].name, ".git");
    for (size_t i = 0; i < entries.len && !is_repo; i++) {
        const char *name = entries.items[i].name;
        char *path = path_join(target, name);
        if (*name != '.' && is_dir(path)) {
            ok &= mine(path, name, out_dir, threads);
            found = true;
        }
        free(path);
    }
    if (!found) {
        const char *slash = strrchr(target, '/');
        ok &= mine(target, slash && slash[1] ? slash + 1 : "root", out_dir, threads);
    } else {
        for (size_t i = 0; i < entries.len; i++)
            if (!is_dir(path_join(target, entries.items[i].name)) && lang_of(entries.items[i].name) >= 0)
                report_row("", entries.items[i].name, "outside_projects", "");
    }

    char *path = path_join(out_dir, REPORT);
    if (!write_file(path, &report)) { fprintf(stderr, "import-miner: cannot write %s: %s\n", path, strerror(errno)); ok = false; }
    return ok ? 0 : 1;
}
