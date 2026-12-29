#include "config.h"
#include "puz.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

constexpr char MAGIC[] = "ACROSS&DOWN";     /* stored with its NUL */
constexpr size_t MAX_FILE = 4 << 20;

enum : size_t {
    OFF_CKSUM = 0x00, OFF_MAGIC = 0x02, OFF_CIB = 0x0E, OFF_MASKED = 0x10,
    OFF_VERSION = 0x18, OFF_SCRAMBLED_CKSUM = 0x1E, OFF_WIDTH = 0x2C,
    OFF_HEIGHT = 0x2D, OFF_NCLUES = 0x2E, OFF_KIND = 0x30,
    OFF_SCRAMBLED_TAG = 0x32, HEADER_SIZE = 0x34,
};

static uint16_t get16(const char *s)
{
    return (uint16_t)((unsigned char)s[0] | (unsigned char)s[1] << 8);
}

static void put16(char *s, unsigned v)
{
    s[0] = (char)(v & 0xFF);
    s[1] = (char)(v >> 8 & 0xFF);
}

static uint16_t cksum(const char *s, size_t n, uint16_t c)
{
    for (size_t i = 0; i < n; i++) {
        c = (uint16_t)(c >> 1 | (c & 1) << 15);
        c = (uint16_t)(c + (unsigned char)s[i]);
    }
    return c;
}

typedef struct {
    const char *s;
    size_t len;
} Str;

/* strings: title, author, copyright, clues..., notes */
static uint16_t cksum_strings(const Str *strings, size_t n, bool with_notes, uint16_t c)
{
    for (size_t i = 0; i < n; i++) {
        bool is_clue = i >= 3 && i < n - 1;
        if (is_clue)
            c = cksum(strings[i].s, strings[i].len, c);
        else if (strings[i].len && (i < 3 || with_notes))
            c = cksum(strings[i].s, strings[i].len + 1, c);
    }
    return c;
}

static uint16_t cksum_file(const char *h, const char *solution, const char *state,
                           size_t cells, const Str *strings, size_t n)
{
    bool with_notes = h[OFF_VERSION] > '1' || h[OFF_VERSION + 2] >= '3';
    uint16_t c = cksum(h + OFF_WIDTH, 8, 0);
    c = cksum(solution, cells, c);
    c = cksum(state, cells, c);
    return cksum_strings(strings, n, with_notes, c);
}

static void parse_sections(Puzzle *p, const char *s, const char *end, size_t cells)
{
    while (end - s >= 8) {
        size_t len = get16(s + 4);
        if ((size_t)(end - s) < 8 + len)
            break;
        const char *data = s + 8;
        size_t total = 8 + len + ((size_t)(end - data) > len ? 1 : 0);
        if (memcmp(s, "GEXT", 4) == 0) {
            if (len == cells)
                memcpy(p->marks, data, cells);
        } else if (memcmp(s, "LTIM", 4) == 0) {
            char tmp[16] = {};
            memcpy(tmp, data, len < sizeof tmp - 1 ? len : sizeof tmp - 1);
            long t = strtol(tmp, nullptr, 10);
            p->elapsed = t > 0 ? t : 0;
        } else if (memcmp(s, "RUSR", 4) != 0) {
            /* RUSR holds multi-letter entries we cannot edit, so it would go
             * stale; keep everything else (rebus solutions included). */
            buf_append(&p->extra, s, 8 + len);
            buf_append(&p->extra, "", 1);
        }
        s += total;
    }
}

Puzzle *puz_parse(const char *data, size_t n, char **err)
{
    /* Some files carry junk before the header, so look for the signature. */
    const char *magic = n ? memmem(data, n, MAGIC, sizeof MAGIC) : nullptr;
    if (!magic || magic - data < (ptrdiff_t)OFF_MAGIC) {
        *err = xstrdup("not an Across Lite .puz file");
        return nullptr;
    }
    const char *h = magic - OFF_MAGIC, *end = data + n;
    size_t left = (size_t)(end - h);
    int width = left > HEADER_SIZE ? (unsigned char)h[OFF_WIDTH] : 0;
    int height = left > HEADER_SIZE ? (unsigned char)h[OFF_HEIGHT] : 0;
    size_t cells = (size_t)width * (size_t)height;
    if (cells == 0 || left < HEADER_SIZE + 2 * cells) {
        *err = xstrdup("the .puz file is truncated or damaged");
        return nullptr;
    }
    const char *solution = h + HEADER_SIZE, *state = solution + cells;

    size_t nstrings = 3 + (size_t)get16(h + OFF_NCLUES) + 1;
    Str *strings = xcalloc(nstrings, sizeof *strings);
    const char *s = state + cells;
    for (size_t i = 0; i < nstrings; i++) {
        const char *nul = s < end ? memchr(s, 0, (size_t)(end - s)) : nullptr;
        if (!nul) {
            if (i == nstrings - 1) {        /* tolerate missing notes */
                strings[i] = (Str){"", 0};
                s = end;
                break;
            }
            free(strings);
            *err = xstrdup("the .puz file is truncated: clues are missing");
            return nullptr;
        }
        strings[i] = (Str){s, (size_t)(nul - s)};
        s = nul + 1;
    }

    Puzzle *p = puzzle_new(width, height);
    memcpy(p->solution, solution, cells);
    memcpy(p->state, state, cells);
    puzzle_index(p);
    /* Never let odd bytes reach the terminal, and keep both grids' blocks equal. */
    bool any_cell = false;
    for (size_t i = 0; i < cells; i++) {
        bool block = puzzle_is_block(p, (int)i / width, (int)i % width);
        any_cell |= !block;
        if (block)
            p->state[i] = p->solution[i];
        else if ((unsigned char)p->state[i] <= ' ' || p->state[i] == CELL_BLOCK
                 || p->state[i] == ':' || p->state[i] == 0x7F)
            p->state[i] = CELL_EMPTY;
    }
    if (!any_cell || p->nclues == 0) {
        puzzle_free(p);
        free(strings);
        *err = xstrdup("the puzzle has no words");
        return nullptr;
    }

    free(p->title);
    free(p->author);
    free(p->copyright);
    free(p->notes);
    p->title = text_clean(strings[0].s, strings[0].len, false);
    p->author = text_clean(strings[1].s, strings[1].len, false);
    p->copyright = text_clean(strings[2].s, strings[2].len, false);
    p->notes = text_clean(strings[nstrings - 1].s, strings[nstrings - 1].len, true);
    for (size_t i = 0; i < p->nclues; i++)
        p->clues[i].text = i + 4 < nstrings
            ? text_clean(strings[3 + i].s, strings[3 + i].len, false)
            : xstrdup("(no clue)");

    p->kind = get16(h + OFF_KIND);
    p->scrambled_tag = get16(h + OFF_SCRAMBLED_TAG);
    p->scrambled_cksum = get16(h + OFF_SCRAMBLED_CKSUM);
    p->checksum_ok = get16(h + OFF_CIB) == cksum(h + OFF_WIDTH, 8, 0)
        && get16(h + OFF_CKSUM) == cksum_file(h, solution, state, cells, strings, nstrings);
    parse_sections(p, s, end, cells);
    free(strings);
    return p;
}

static void add_section(Buf *b, const char *name, const void *data, size_t n)
{
    char h[8];
    memcpy(h, name, 4);
    put16(h + 4, (unsigned)n);
    put16(h + 6, cksum(data, n, 0));
    buf_append(b, h, sizeof h);
    buf_append(b, data, n);
    buf_append(b, "", 1);
}

Buf puz_serialize(const Puzzle *p)
{
    size_t cells = (size_t)(p->width * p->height);
    char h[HEADER_SIZE] = {};
    memcpy(h + OFF_MAGIC, MAGIC, sizeof MAGIC);
    memcpy(h + OFF_VERSION, "2.0", 4);      /* 2.0 means UTF-8 text */
    put16(h + OFF_SCRAMBLED_CKSUM, p->scrambled_cksum);
    h[OFF_WIDTH] = (char)p->width;
    h[OFF_HEIGHT] = (char)p->height;
    put16(h + OFF_NCLUES, (unsigned)p->nclues);
    put16(h + OFF_KIND, p->kind);
    put16(h + OFF_SCRAMBLED_TAG, p->scrambled_tag);

    size_t n = p->nclues + 4;
    Str *strings = xcalloc(n, sizeof *strings);
    strings[0].s = p->title;
    strings[1].s = p->author;
    strings[2].s = p->copyright;
    for (size_t i = 0; i < p->nclues; i++)
        strings[3 + i].s = p->clues[i].text;
    strings[n - 1].s = p->notes;
    for (size_t i = 0; i < n; i++)
        strings[i].len = strlen(strings[i].s);

    uint16_t cib = cksum(h + OFF_WIDTH, 8, 0);
    uint16_t parts[4] = {
        cib, cksum(p->solution, cells, 0), cksum(p->state, cells, 0),
        cksum_strings(strings, n, true, 0),
    };
    put16(h + OFF_CIB, cib);
    put16(h + OFF_CKSUM, cksum_file(h, p->solution, p->state, cells, strings, n));
    for (int i = 0; i < 4; i++) {
        h[OFF_MASKED + i] = (char)("ICHE"[i] ^ (parts[i] & 0xFF));
        h[OFF_MASKED + 4 + i] = (char)("ATED"[i] ^ parts[i] >> 8);
    }

    Buf b = {};
    buf_append(&b, h, sizeof h);
    buf_append(&b, p->solution, cells);
    buf_append(&b, p->state, cells);
    for (size_t i = 0; i < n; i++)
        buf_append(&b, strings[i].s, strings[i].len + 1);
    free(strings);

    if (p->extra.len)
        buf_append(&b, p->extra.data, p->extra.len);
    char timer[32];
    int len = snprintf(timer, sizeof timer, "%ld,1", p->elapsed);
    add_section(&b, "LTIM", timer, (size_t)len);
    add_section(&b, "GEXT", p->marks, cells);
    return b;
}

Puzzle *puz_load(const char *path, char **err)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        *err = xstrdup(strerror(errno));
        return nullptr;
    }
    Buf b = {};
    char chunk[8192];
    size_t n;
    while (b.len <= MAX_FILE && (n = fread(chunk, 1, sizeof chunk, f)) > 0)
        buf_append(&b, chunk, n);
    bool failed = ferror(f);
    fclose(f);
    Puzzle *p = nullptr;
    if (failed)
        *err = xstrdup("read error");
    else if (b.len > MAX_FILE)
        *err = xstrdup("file is too large to be a .puz puzzle");
    else
        p = puz_parse(b.data, b.len, err);
    buf_free(&b);
    return p;
}

bool puz_store(const Puzzle *p, const char *path, char **err)
{
    char *tmp = xasprintf("%s.tmp%ld", path, (long)getpid());
    Buf b = puz_serialize(p);
    FILE *f = fopen(tmp, "wb");
    bool ok = f != nullptr;
    if (f) {
        ok = fwrite(b.data, 1, b.len, f) == b.len;
        ok = fflush(f) == 0 && ok;
        ok = fsync(fileno(f)) == 0 && ok;
        ok = fclose(f) == 0 && ok;
        ok = ok && rename(tmp, path) == 0;
    }
    if (!ok) {
        *err = xstrdup(strerror(errno));
        if (f)
            unlink(tmp);
    }
    buf_free(&b);
    free(tmp);
    return ok;
}

bool puz_probe(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    char h[OFF_MAGIC + sizeof MAGIC];
    bool ok = fread(h, 1, sizeof h, f) == sizeof h
        && memcmp(h + OFF_MAGIC, MAGIC, sizeof MAGIC) == 0;
    fclose(f);
    return ok;
}
