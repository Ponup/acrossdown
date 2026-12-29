#include "config.h"
#include "generator.h"
#include "json.h"
#include "ollama.h"
#include "puz.h"
#include "save.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures;

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++; \
        } \
    } while (0)

static void test_json(void)
{
    static const char s[] = "{\"a\":[1,-2.5e1,true,null],\"s\":\"x\\n\\u00e9\\ud83d\\ude00\"} tail";
    const char *end = nullptr;
    Json *j = json_parse(s, strlen(s), &end);
    CHECK(j && json_get(j, "a")->count == 4 && json_get(j, "a")->items[1]->number == -25);
    CHECK(j && strcmp(json_get_string(j, "s"), "x\n\u00e9\U0001F600") == 0);
    CHECK(end && strcmp(end, " tail") == 0);
    json_free(j);

    static const char *const bad[] = {"", "{", "[1,", "{\"a\" 1}", "\"abc", "[1 2]", "\"\\u12\"", "tru"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
        CHECK(!json_parse(bad[i], strlen(bad[i]), nullptr));
    char deep[5000];
    memset(deep, '[', sizeof deep);
    CHECK(!json_parse(deep, sizeof deep, nullptr));

    Buf b = {};
    json_append_quoted(&b, "a\"\\\n");
    CHECK(strcmp(b.data, "\"a\\\"\\\\\\u000a\"") == 0);
    buf_free(&b);
}

static void test_text(void)
{
    char *s = text_clean("\x93hi\x94 caf\xe9 \x1b[31m", 15, false);
    CHECK(strcmp(s, "\u201chi\u201d caf\u00e9  [31m") == 0);
    free(s);
    Span l[8];
    CHECK(text_wrap("one two three", 7, l, 8) == 2 && l[0].len == 7 && l[1].start == 8);
    CHECK(text_wrap("abcdefghij", 4, l, 8) == 3 && l[2].len == 2);
    CHECK(text_wrap("", 4, l, 8) == 1 && l[0].len == 0);
    CHECK(text_wrap("a\n\nb", 4, l, 8) == 3 && l[1].len == 0);
}

static void test_entries(void)
{
    EntryList e = {};
    CHECK(entries_add(&e, "leader", "One in charge", 15));
    CHECK(!entries_add(&e, "LEADERS", "Those in charge", 15));
    CHECK(!entries_add(&e, "ab", "Too short", 15));
    CHECK(!entries_add(&e, "strategy", "Too long", 7));
    CHECK(!entries_add(&e, "market", "Stock market, e.g.", 15));
    CHECK(!entries_add(&e, "teamwork", "Good team work", 15));
    CHECK(!entries_add(&e, "na\u00efve", "Innocent", 15));
    CHECK(!entries_add(&e, "budget", "  ", 15));
    CHECK(entries_add(&e, "cash flow", "Money in and out", 15));
    CHECK(e.count == 2 && strcmp(e.items[1].word, "CASHFLOW") == 0);
    CHECK(e.count == 2 && strstr(e.items[1].clue, "(2 words)"));
    entries_free(&e);

    /* A reply cut off mid-way still yields its complete entries. */
    static const char cut[] = "{\"entries\":[{\"word\":\"brand\",\"clue\":\"Company identity\"},"
                              "{\"word\":\"goal\",\"clue\":\"Aim\"},{\"word\":\"prof";
    ollama_parse_entries(cut, strlen(cut), 15, &e);
    CHECK(e.count == 2);
    entries_free(&e);

    static const char good[] = "{\"description\":\" All about\\nmoney. \"}";
    char *text = ollama_parse_description(good, strlen(good));
    CHECK(text && strcmp(text, "All about money.") == 0);
    free(text);
    static const char blank[] = "{\"description\":\"  \"}";
    CHECK(!ollama_parse_description(blank, strlen(blank)));
    CHECK(!ollama_parse_description(good, strlen(good) - 4));
}

static const char *const words[] = {
    "leader", "strategy", "budget", "profit", "manager", "vision", "team", "brand", "growth",
    "market", "network", "revenue", "mentor", "startup", "merger", "asset", "equity", "goal",
    "agenda", "delegate", "innovate", "risk", "sales", "audit",
};
constexpr size_t NWORDS = sizeof words / sizeof *words;

/* Each clue is its word reversed, so that the match can be verified. */
static void make_entries(EntryList *e)
{
    for (size_t i = 0; i < NWORDS; i++) {
        char rev[32] = {};
        size_t n = strlen(words[i]);
        for (size_t k = 0; k < n; k++)
            rev[k] = words[i][n - 1 - k];
        CHECK(entries_add(e, words[i], rev, 15));
    }
}

static void test_generator(void)
{
    EntryList e = {};
    make_entries(&e);
    for (unsigned seed = 1; seed <= 10; seed++) {
        Puzzle *p = generate_layout(&e, 15, seed, 20);
        CHECK(p);
        if (!p)
            continue;
        CHECK(p->width <= 15 && p->height <= 15);
        CHECK(p->nclues >= 12);
        /* Every run of letters in the grid is a listed word with its own clue. */
        for (size_t i = 0; i < p->nclues; i++) {
            const Clue *c = &p->clues[i];
            CHECK(c->text && strlen(c->text) == (size_t)c->len);
            for (int k = 0; c->text && k < c->len; k++)
                CHECK(p->solution[clue_cell(p, c, k)] == (c->text[c->len - 1 - k] & ~32));
        }
        puzzle_free(p);
    }
    entries_free(&e);
}

static void test_roundtrip(void)
{
    EntryList e = {};
    make_entries(&e);
    Puzzle *p = generate_layout(&e, 13, 7, 20);
    entries_free(&e);
    CHECK(p);
    if (!p)
        return;
    free(p->title);
    p->title = xstrdup("Caf\u00e9 \u201cquotes\u201d");
    free(p->notes);
    p->notes = xstrdup("A short description.");
    int cell = clue_cell(p, &p->clues[0], 0);
    p->state[cell] = 'Q';
    CHECK(puzzle_check(p) == 1);
    puzzle_reveal(p, clue_cell(p, &p->clues[0], 1));
    p->elapsed = 3725;

    char *path = nullptr, *err = nullptr;
    char dir[] = "/tmp/acrossdown-test-XXXXXX";
    CHECK(mkdtemp(dir));
    setenv("XDG_DATA_HOME", dir, 1);
    CHECK(!save_latest());
    CHECK(save_store(p, &path, &err));
    char *latest = save_latest();
    CHECK(path && latest && strcmp(path, latest) == 0);
    Puzzle *q = puz_load(path, &err);
    CHECK(q);
    if (q) {
        size_t cells = (size_t)(p->width * p->height);
        CHECK(q->checksum_ok);
        CHECK(strcmp(q->title, p->title) == 0);
        CHECK(strcmp(q->notes, p->notes) == 0);
        CHECK(q->elapsed == 3725);
        CHECK(memcmp(q->state, p->state, cells) == 0);
        CHECK(memcmp(q->marks, p->marks, cells) == 0);
        CHECK(puzzle_hash(q) == puzzle_hash(p));
        CHECK(!puzzle_solved(q));
        memcpy(q->state, q->solution, cells);
        CHECK(puzzle_solved(q));
    }
    puzzle_free(q);
    unlink(path);
    char *sub = xasprintf("%s/acrossdown", dir);
    rmdir(sub);
    rmdir(dir);
    free(sub);
    free(path);
    free(latest);

    /* No truncation or corrupted byte may crash the parser. */
    Buf b = puz_serialize(p);
    for (size_t n = 0; n < b.len; n++) {
        char *copy = xcalloc(n, 1);     /* exact size, so sanitizers see overreads */
        memcpy(copy, b.data, n);
        err = nullptr;
        puzzle_free(puz_parse(copy, n, &err));
        free(err);
        free(copy);
    }
    for (size_t n = 0; n < b.len; n++) {
        char old = b.data[n];
        b.data[n] = (char)(old ^ 0xA5);
        err = nullptr;
        puzzle_free(puz_parse(b.data, b.len, &err));
        free(err);
        b.data[n] = old;
    }
    buf_free(&b);
    puzzle_free(p);
}

int main(void)
{
    test_json();
    test_text();
    test_entries();
    test_generator();
    test_roundtrip();
    if (failures)
        fprintf(stderr, "%d check(s) failed\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
