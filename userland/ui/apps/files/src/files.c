#include "files.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int by_kind_then_name(const void *a, const void *b) {
    const struct files_entry *x = a, *y = b;
    if (x->dir != y->dir) {
        return x->dir ? -1 : 1;
    }
    return strcmp(x->name, y->name);
}

void files_sort(struct files_list *l) {
    qsort(l->e, l->n < FILES_MAX ? l->n : FILES_MAX, sizeof l->e[0], by_kind_then_name);
}

bool files_join(const char *dir, const char *name, char *out) {
    size_t d = strlen(dir), n = strlen(name);
    bool slash = d > 0 && dir[d - 1] == '/';
    out[0] = '\0';
    if (n == 0 || strcmp(name, ".") == 0 || strcmp(name, "..") == 0 || strchr(name, '/') != NULL ||
        d == 0 || dir[0] != '/' || d + n + 2u > FILES_PATH) {
        return false;
    }
    memcpy(out, dir, d);
    if (!slash) {
        out[d++] = '/';
    }
    memcpy(out + d, name, n + 1u);
    return true;
}

void files_parent(const char *path, char *out) {
    size_t n = strlen(path);
    while (n > 1 && path[n - 1] == '/') {
        n--; /* trailing slashes are not a name */
    }
    while (n > 1 && path[n - 1] != '/') {
        n--;
    }
    while (n > 1 && path[n - 1] == '/') {
        n--;
    }
    n = n == 0 || n >= FILES_PATH || path[0] != '/' ? 1 : n;
    memcpy(out, n == 1 ? "/" : path, n);
    out[n] = '\0';
}

int32_t files_columns(const struct files_grid *g) {
    int32_t c = g->cell_w > 0 ? g->w / g->cell_w : 1;
    return c < 1 ? 1 : c;
}

void files_cell(const struct files_grid *g, uint32_t i, int32_t *x, int32_t *y) {
    int32_t columns = files_columns(g);
    *x = g->x + (int32_t)(i % (uint32_t)columns) * g->cell_w;
    *y = g->y + (int32_t)(i / (uint32_t)columns) * g->cell_h - g->scroll;
}

int32_t files_entry_at(const struct files_grid *g, uint32_t n, int32_t x, int32_t y) {
    int32_t columns = files_columns(g), column, row;
    int64_t i;
    if (x < g->x || y < g->y || x >= g->x + g->w || y >= g->y + g->h || g->cell_w <= 0 || g->cell_h <= 0) {
        return -1;
    }
    column = (x - g->x) / g->cell_w, row = (y - g->y + g->scroll) / g->cell_h;
    i = (int64_t)row * columns + column;
    return column < columns && row >= 0 && i < (int64_t)n ? (int32_t)i : -1;
}

int32_t files_scroll_max(const struct files_grid *g, uint32_t n) {
    int32_t columns = files_columns(g);
    int32_t rows = (int32_t)((n + (uint32_t)columns - 1u) / (uint32_t)columns);
    int32_t over = rows * g->cell_h - g->h;
    return over > 0 ? over : 0;
}

int32_t files_scroll_clamp(const struct files_grid *g, uint32_t n, int32_t scroll) {
    int32_t most = files_scroll_max(g, n);
    return scroll < 0 ? 0 : (scroll > most ? most : scroll);
}

void files_visit(struct files_history *h, const char *path) {
    if (h->n != 0 && strcmp(h->path[h->at], path) == 0) {
        return; /* here already */
    }
    if (h->n != 0 && h->at + 1u == FILES_HISTORY) { /* full: the oldest goes */
        memmove(h->path[0], h->path[1], sizeof h->path[0] * (FILES_HISTORY - 1u));
        h->at--;
    }
    h->at = h->n == 0 ? 0 : h->at + 1u;
    snprintf(h->path[h->at], FILES_PATH, "%s", path);
    h->n = h->at + 1u; /* what was ahead is forgotten */
}

const char *files_back(struct files_history *h) {
    return h->n != 0 && h->at > 0 ? h->path[--h->at] : NULL;
}

const char *files_forward(struct files_history *h) {
    return h->at + 1u < h->n ? h->path[++h->at] : NULL;
}

void files_size_text(uint64_t bytes, char *out) {
    static const char *const unit[] = {"B", "KB", "MB", "GB", "TB"};
    uint32_t u = 0;
    uint64_t whole = bytes, tenth = 0;
    while (whole >= 1024u && u < 4u) {
        tenth = (whole % 1024u) * 10u / 1024u;
        whole /= 1024u, u++;
    }
    if (u == 0 || whole >= 10u) {
        snprintf(out, FILES_SIZE_TEXT, "%llu %s", (unsigned long long)whole, unit[u]);
    } else {
        snprintf(out, FILES_SIZE_TEXT, "%llu.%llu %s", (unsigned long long)whole, (unsigned long long)tenth, unit[u]);
    }
}

enum files_choose files_choose_of(const char *word) {
    static const char *const words[] = {"", "open", "save", "folder"};
    for (uint32_t i = 1; i < 4u; i++) {
        if (strcmp(word, words[i]) == 0) {
            return (enum files_choose)i;
        }
    }
    return CHOOSE_NOTHING;
}

bool files_name_key(char *name, uint32_t keysym) {
    size_t n = strlen(name);
    if (keysym == 0xff08u) { /* BackSpace */
        name[n > 0 ? n - 1 : 0] = '\0';
        return true;
    }
    if (keysym < 0x20u || keysym > 0x7eu) {
        return false;
    }
    if (keysym != '/' && n + 1 < FILES_NAME) {
        name[n] = (char)keysym, name[n + 1] = '\0';
    }
    return true;
}

bool files_choice(enum files_choose mode, const char *dir, const char *name, char *out) {
    out[0] = '\0';
    if (mode == CHOOSE_FOLDER) {
        return snprintf(out, FILES_PATH, "%s", dir) < (int)FILES_PATH;
    }
    return mode != CHOOSE_NOTHING && files_join(dir, name, out);
}

const char *files_leaf(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash == NULL ? path : (slash[1] != '\0' ? slash + 1 : "/");
}

void files_free_name(const char *name, uint32_t attempt, char *out) {
    const char *dot = strrchr(name, '.');
    size_t stem = dot != NULL && dot != name ? (size_t)(dot - name) : strlen(name);
    if (attempt == 0) {
        snprintf(out, FILES_NAME, "%s", name);
    } else {
        snprintf(out, FILES_NAME, "%.*s %u%s", (int)(stem < FILES_NAME - 16u ? stem : FILES_NAME - 16u), name, attempt + 1u,
                 name + stem);
    }
}

bool files_clip_text(const char *path, char *out) {
    out[0] = '\0';
    if (path[0] != '/' || strlen(path) >= FILES_PATH || strchr(path, '\n') != NULL) {
        return false;
    }
    snprintf(out, FILES_CLIP, "file://%s\n", path);
    return true;
}

bool files_clip_path(const char *text, char *out) {
    size_t n = 0;
    out[0] = '\0';
    if (strncmp(text, "file:///", 8) != 0) {
        return false;
    }
    text += 7;
    while (text[n] != '\0' && text[n] != '\n' && text[n] != '\r') {
        n++;
    }
    if (n >= FILES_PATH) {
        return false;
    }
    memcpy(out, text, n);
    out[n] = '\0';
    return true;
}

static bool ends_with(const char *name, const char *ending) {
    size_t n = strlen(name), e = strlen(ending);
    if (n <= e) {
        return false;
    }
    for (size_t i = 0; i < e; i++) {
        char c = name[n - e + i];
        if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != ending[i]) {
            return false;
        }
    }
    return true;
}

const char *files_type(const char *name, bool dir) {
    static const struct {
        const char *ending, *type;
    } kinds[] = {{".txt", "Text file"},   {".md", "Text file"},     {".log", "Text file"},      {".conf", "Text file"},
                 {".png", "Picture"},     {".jpg", "Picture"},      {".jpeg", "Picture"},       {".gif", "Picture"},
                 {".bmp", "Picture"},     {".mp4", "Film"},         {".mkv", "Film"},           {".webm", "Film"},
                 {".mp3", "Sound"},       {".wav", "Sound"},        {".flac", "Sound"},         {".ogg", "Sound"},
                 {".zip", "Archive"},     {".tar", "Archive"},      {".gz", "Archive"},         {".xz", "Archive"},
                 {".c", "Program source"}, {".h", "Program source"}, {".go", "Program source"}, {".sh", "Program source"}};
    for (size_t i = 0; !dir && i < sizeof kinds / sizeof kinds[0]; i++) {
        if (ends_with(name, kinds[i].ending)) {
            return kinds[i].type;
        }
    }
    return dir ? "Folder" : "File";
}

#define PLAYER "/usr/bin/rio-vlc"
#define RECORDER "/usr/bin/rio-recorder"
#define PICTURES "/usr/bin/rio-pictures"

static const char *const compress_kinds[FILES_COMPRESS_KINDS] = {"zip", "7z", "tar.gz", "tar.xz", "tar.bz2", "tar.lzma", "tar"};

const char *files_compress_kind(uint32_t index) {
    return index < FILES_COMPRESS_KINDS ? compress_kinds[index] : NULL;
}

bool files_is_archive(enum filekind kind, const char *name) {
    return filekind_family_of(kind) == FILEKIND_FAMILY_ARCHIVE || ends_with(name, ".lzma");
}

const char *files_opener(const char *name) {
    const char *type = files_type(name, false);
    if (ends_with(name, ".wav")) {
        return RECORDER; /* a recording: where it was made (Matt, 2026-12-29) */
    }
    if (ends_with(name, ".lzma")) {
        return FILES_ARCHIVES; /* the one packed kind whose first bytes do not say what it is */
    }
    if (ends_with(name, ".png") || ends_with(name, ".jpg") || ends_with(name, ".jpeg")) {
        return PICTURES; /* the two kinds the viewer decodes */
    }
    return strcmp(type, "Film") == 0 || strcmp(type, "Sound") == 0 ? PLAYER : NULL;
}

/* The kinds that have a program of their own whatever their family's does. */
static const char *program_of_kind(enum filekind kind) {
    switch (kind) {
    case FILEKIND_WAV:
        return RECORDER;
    case FILEKIND_PNG:
    case FILEKIND_JPEG:
        return PICTURES;
    case FILEKIND_MIDI:
        return ""; /* nothing plays it: the player has no synthesiser */
    default:
        return NULL;
    }
}

/* What a family opens as, when the kind has no program of its own. */
static struct files_opening opening_of_family(enum filekind_family family) {
    switch (family) {
    case FILEKIND_FAMILY_SOUND:
    case FILEKIND_FAMILY_FILM:
        return (struct files_opening){FILES_OPEN_WITH, PLAYER};
    case FILEKIND_FAMILY_ARCHIVE:
        return (struct files_opening){FILES_OPEN_WITH, FILES_ARCHIVES};
    case FILEKIND_FAMILY_TEXT:
    case FILEKIND_FAMILY_SCRIPT:
        return (struct files_opening){FILES_OPEN_AS_TEXT, NULL};
    default:
        return (struct files_opening){FILES_OPEN_NOTHING, NULL};
    }
}

struct files_opening files_opening_of(enum filekind kind, const char *name) {
    const char *own = program_of_kind(kind), *by_name = files_opener(name);
    if (kind == FILEKIND_UNKNOWN && by_name != NULL) {
        return (struct files_opening){FILES_OPEN_WITH, by_name};
    }
    if (kind == FILEKIND_EMPTY || kind == FILEKIND_SVG) {
        return (struct files_opening){FILES_OPEN_AS_TEXT, NULL}; /* a new file is written in; an SVG is text nothing here draws */
    }
    if (own != NULL) {
        return own[0] != '\0' ? (struct files_opening){FILES_OPEN_WITH, own} : (struct files_opening){FILES_OPEN_NOTHING, NULL};
    }
    return opening_of_family(filekind_family_of(kind));
}

void files_count_text(uint32_t objects, bool selected, char *out) {
    snprintf(out, FILES_COUNT_TEXT, "%u object%s%s", objects, objects == 1 ? "" : "s", selected ? ", 1 selected" : "");
}

static const char *line_after(const char *line) {
    const char *end = strchr(line, '\n');
    return end != NULL ? end + 1 : NULL;
}

/* Whether the list calls disk `name` one that may be pulled out. */
static bool is_removable(const char *proc_disks, const char *name) {
    char disk[32], role[16];
    for (const char *line = proc_disks; line != NULL && *line != '\0'; line = line_after(line)) {
        if (sscanf(line, "disk %31s %*s %*s %*s %*s %15s", disk, role) == 2 && strcmp(disk, name) == 0) {
            return strcmp(role, "removable") == 0;
        }
    }
    return false;
}

uint32_t files_waiting_disks(const char *proc_disks, struct files_waiting out[FILES_WAITING]) {
    char name[24], on[32], kind[16], flags[64], at[96], label[64];
    uint32_t n = 0;
    for (const char *line = proc_disks; line != NULL && *line != '\0' && n < FILES_WAITING; line = line_after(line)) {
        label[0] = '\0';
        bool mounted;
        if (sscanf(line, "part %23s %31s %*s %*s %15s %63s %95s %63[^\n]", name, on, kind, flags, at, label) < 5 ||
            !is_removable(proc_disks, on)) {
            continue;
        }
        mounted = strstr(flags, "mounted") != NULL && strncmp(at, "/volumes/", 9) == 0 && at[9] != '\0';
        if (!mounted && (strcmp(kind, "unknown") == 0 || strstr(flags, "mounted") != NULL)) {
            continue; /* nothing to open, or mounted somewhere that is not under Volumes */
        }
        out[n].mounted = mounted;
        snprintf(out[n].volume, sizeof out[n].volume, "%s", name);
        snprintf(out[n].shown, sizeof out[n].shown, "%s",
                 mounted ? at + 9 : (label[0] != '\0' && strcmp(label, "-") != 0 ? label : name));
        n++;
    }
    return n;
}

bool files_mounted_at(const char *proc_disks, const char *name, char at[FILES_PATH]) {
    char part[32], flags[64], place[FILES_PATH];
    for (const char *line = proc_disks; line != NULL && *line != '\0'; line = line_after(line)) {
        if (sscanf(line, "part %31s %*s %*s %*s %*s %63s %511s", part, flags, place) == 3 && strcmp(part, name) == 0) {
            bool mounted = strstr(flags, "mounted") != NULL && place[0] == '/';
            if (mounted) {
                snprintf(at, FILES_PATH, "%s", place);
            }
            return mounted;
        }
    }
    return false;
}
