#include "config.h"
#include "generator.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---- word list ---------------------------------------------------------- */

static bool similar(const char *a, const char *b)
{
    /* Equal, or one is the plural of the other. */
    size_t la = strlen(a), lb = strlen(b);
    if (la > lb)
        return similar(b, a);
    return strncmp(a, b, la) == 0 && (la == lb || (lb == la + 1 && b[la] == 'S'));
}

static bool clue_contains(const char *clue, const char *word)
{
    /* Compare letters only, so "team work" still gives away TEAMWORK. A match
     * must start at a word boundary, so that ART may be clued by "party". */
    for (size_t i = 0; clue[i]; i++) {
        if (!isalpha((unsigned char)clue[i]) || (i && isalpha((unsigned char)clue[i - 1])))
            continue;
        size_t k = 0;
        for (size_t j = i; clue[j] && word[k]; j++) {
            if (clue[j] == ' ' || clue[j] == '-')
                continue;
            if (toupper((unsigned char)clue[j]) != word[k])
                break;
            k++;
        }
        if (!word[k])
            return true;
    }
    return false;
}

bool entries_add(EntryList *list, const char *raw, const char *raw_clue, int max_len)
{
    char word[MAX_GRID + 1];
    int len = 0, parts = 1;
    while (*raw == ' ')
        raw++;
    for (const char *s = raw; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (isalpha(c)) {
            if (len >= max_len || len >= MAX_GRID)
                return false;
            word[len++] = (char)toupper(c);
        } else if (c == ' ' || c == '-') {
            if (isalpha((unsigned char)s[1]))
                parts++;
        } else if (c != '\'' && c != '.') {
            return false;
        }
    }
    word[len] = '\0';
    if (len < MIN_WORD || parts > 3)
        return false;
    for (size_t i = 0; i < list->count; i++)
        if (similar(word, list->items[i].word))
            return false;

    char *clue = text_clean(raw_clue, strlen(raw_clue), false);
    size_t n = strlen(clue), lead = strspn(clue, " ");
    while (n > lead && clue[n - 1] == ' ')
        clue[--n] = '\0';
    if (n == lead || clue_contains(clue, word)) {
        free(clue);
        return false;
    }
    char *final = parts > 1 ? xasprintf("%s (%d words)", clue + lead, parts)
                            : xstrdup(clue + lead);
    free(clue);
    list->items = xrealloc(list->items, (list->count + 1) * sizeof *list->items);
    list->items[list->count++] = (Entry){xstrdup(word), final};
    return true;
}

void entries_free(EntryList *list)
{
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].word);
        free(list->items[i].clue);
    }
    free(list->items);
    *list = (EntryList){};
}

/* ---- layout ------------------------------------------------------------- */

typedef struct {
    int entry, row, col;
    Dir dir;
} Placement;

typedef struct {
    int size;
    char cell[MAX_GRID][MAX_GRID];      /* 0 = empty */
    uint8_t used[MAX_GRID][MAX_GRID];   /* bit per direction */
    Placement *placed;
    size_t nplaced;
    int crossings, letters;
} Layout;

static unsigned rng_next(unsigned *state)
{
    unsigned x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *state = x;
}

static char at(const Layout *g, int r, int c)
{
    return r < 0 || c < 0 || r >= g->size || c >= g->size ? 0 : g->cell[r][c];
}

/* Number of crossings if the word fits here, or -1 if it does not. */
static int try_place(const Layout *g, const char *word, int len, int r, int c, Dir dir)
{
    int dr = dir == DIR_DOWN, dc = dir == DIR_ACROSS, crossings = 0;
    if (at(g, r - dr, c - dc) || at(g, r + dr * len, c + dc * len))
        return -1;
    for (int i = 0; i < len; i++) {
        int y = r + dr * i, x = c + dc * i;
        if (g->cell[y][x]) {
            if (g->cell[y][x] != word[i] || g->used[y][x] & (1 << dir))
                return -1;
            crossings++;
        } else if (at(g, y + dc, x + dr) || at(g, y - dc, x - dr)) {
            return -1;                  /* would touch a parallel word */
        }
    }
    return crossings;
}

static void place(Layout *g, const char *word, int len, Placement at_, int crossings)
{
    int dr = at_.dir == DIR_DOWN, dc = at_.dir == DIR_ACROSS;
    for (int i = 0; i < len; i++) {
        g->cell[at_.row + dr * i][at_.col + dc * i] = word[i];
        g->used[at_.row + dr * i][at_.col + dc * i] |= (uint8_t)(1 << at_.dir);
    }
    g->placed[g->nplaced++] = at_;
    g->crossings += crossings;
    g->letters += len;
}

static bool place_best(Layout *g, const EntryList *list, int entry, unsigned *rng)
{
    const char *word = list->items[entry].word;
    int len = (int)strlen(word), best = -1, best_crossings = 0;
    Placement where = {};
    for (int d = 0; d < 2; d++) {
        int rows = d == DIR_DOWN ? g->size - len : g->size - 1;
        int cols = d == DIR_ACROSS ? g->size - len : g->size - 1;
        for (int r = 0; r <= rows; r++) {
            for (int c = 0; c <= cols; c++) {
                int crossings = try_place(g, word, len, r, c, (Dir)d);
                if (crossings < 1)
                    continue;
                int score = crossings * 16 + (int)(rng_next(rng) % 16);
                if (score > best) {
                    best = score;
                    best_crossings = crossings;
                    where = (Placement){entry, r, c, (Dir)d};
                }
            }
        }
    }
    if (best < 0)
        return false;
    place(g, word, len, where, best_crossings);
    return true;
}

static void attempt(Layout *g, const EntryList *list, int size, unsigned *rng, int *order)
{
    Placement *placed = g->placed;
    *g = (Layout){.size = size, .placed = placed};
    int n = (int)list->count;
    for (int i = 0; i < n; i++) {
        int j = (int)(rng_next(rng) % (unsigned)(i + 1));
        order[i] = order[j];
        order[j] = i;
    }
    /* Roughly longest first: long words are hard to fit later on. */
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0; j--) {
            size_t a = strlen(list->items[order[j - 1]].word);
            size_t b = strlen(list->items[order[j]].word);
            if (a + rng_next(rng) % 3 >= b)
                break;
            int t = order[j];
            order[j] = order[j - 1];
            order[j - 1] = t;
        }

    const char *first = list->items[order[0]].word;
    int len = (int)strlen(first);
    place(g, first, len, (Placement){order[0], size / 2, (size - len) / 2, DIR_ACROSS}, 0);
    order[0] = -1;
    for (bool progress = true; progress;) {
        progress = false;
        for (int i = 1; i < n; i++) {
            if (order[i] >= 0 && place_best(g, list, order[i], rng)) {
                order[i] = -1;
                progress = true;
            }
        }
    }
}

static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static Puzzle *to_puzzle(const Layout *g, const EntryList *list)
{
    int top = g->size, left = g->size, bottom = 0, right = 0;
    for (int r = 0; r < g->size; r++)
        for (int c = 0; c < g->size; c++)
            if (g->cell[r][c]) {
                if (r < top) top = r;
                if (r > bottom) bottom = r;
                if (c < left) left = c;
                if (c > right) right = c;
            }
    Puzzle *p = puzzle_new(right - left + 1, bottom - top + 1);
    for (int r = top; r <= bottom; r++)
        for (int c = left; c <= right; c++)
            if (g->cell[r][c]) {
                int i = cell_index(p, r - top, c - left);
                p->solution[i] = g->cell[r][c];
                p->state[i] = CELL_EMPTY;
            }
    puzzle_index(p);
    for (size_t i = 0; i < g->nplaced; i++) {
        const Placement *w = &g->placed[i];
        int k = p->clue_at[w->dir][cell_index(p, w->row - top, w->col - left)];
        p->clues[k].text = xstrdup(list->items[w->entry].clue);
    }
    return p;
}

Puzzle *generate_layout(const EntryList *list, int size, unsigned seed, int budget_ms)
{
    if (list->count < 2 || size < MIN_GRID || size > MAX_GRID)
        return nullptr;
    for (size_t i = 0; i < list->count; i++)
        if (strlen(list->items[i].word) > (size_t)size)
            return nullptr;
    unsigned rng = seed ? seed : 1;
    int *order = xcalloc(list->count, sizeof *order);
    Layout cur = {.placed = xcalloc(list->count, sizeof(Placement))};
    Layout best = {.placed = xcalloc(list->count, sizeof(Placement))};
    int best_score = -1;
    long deadline = now_ms() + budget_ms;
    do {
        attempt(&cur, list, size, &rng, order);
        int score = cur.letters + 6 * cur.crossings + 10 * (int)cur.nplaced;
        if (score > best_score) {
            best_score = score;
            Layout t = best;
            best = cur;
            cur = t;
        }
    } while (now_ms() < deadline);
    Puzzle *p = best.nplaced >= 2 ? to_puzzle(&best, list) : nullptr;
    free(order);
    free(cur.placed);
    free(best.placed);
    return p;
}
