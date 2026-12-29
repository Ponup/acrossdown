#include "config.h"
#include "puzzle.h"

#include <stdlib.h>
#include <string.h>

Puzzle *puzzle_new(int width, int height)
{
    Puzzle *p = xcalloc(1, sizeof *p);
    size_t n = (size_t)width * (size_t)height;
    p->width = width;
    p->height = height;
    p->solution = xcalloc(n, 1);
    p->state = xcalloc(n, 1);
    memset(p->solution, CELL_BLOCK, n);
    memset(p->state, CELL_BLOCK, n);
    p->marks = xcalloc(n, 1);
    p->numbers = xcalloc(n, sizeof *p->numbers);
    for (int d = 0; d < 2; d++)
        p->clue_at[d] = xcalloc(n, sizeof *p->clue_at[d]);
    p->title = xstrdup("");
    p->author = xstrdup("");
    p->copyright = xstrdup("");
    p->notes = xstrdup("");
    p->kind = 1;
    p->checksum_ok = true;
    return p;
}

void puzzle_free(Puzzle *p)
{
    if (!p)
        return;
    for (size_t i = 0; i < p->nclues; i++)
        free(p->clues[i].text);
    free(p->clues);
    free(p->solution);
    free(p->state);
    free(p->marks);
    free(p->numbers);
    free(p->clue_at[0]);
    free(p->clue_at[1]);
    free(p->title);
    free(p->author);
    free(p->copyright);
    free(p->notes);
    buf_free(&p->extra);
    free(p);
}

bool puzzle_is_block(const Puzzle *p, int r, int c)
{
    if (r < 0 || c < 0 || r >= p->height || c >= p->width)
        return true;
    char ch = p->solution[cell_index(p, r, c)];
    return ch == CELL_BLOCK || ch == ':';   /* ':' is a diagramless block */
}

static void add_clue(Puzzle *p, int number, Dir dir, int r, int c)
{
    int dr = dir == DIR_DOWN, dc = dir == DIR_ACROSS, len = 0;
    while (!puzzle_is_block(p, r + dr * len, c + dc * len)) {
        p->clue_at[dir][cell_index(p, r + dr * len, c + dc * len)] = (int)p->nclues;
        len++;
    }
    p->clues = xrealloc(p->clues, (p->nclues + 1) * sizeof *p->clues);
    p->clues[p->nclues++] = (Clue){number, dir, r, c, len, nullptr};
}

void puzzle_index(Puzzle *p)
{
    int number = 0;
    for (int i = 0; i < p->width * p->height; i++) {
        p->numbers[i] = 0;
        p->clue_at[0][i] = p->clue_at[1][i] = -1;
    }
    for (int r = 0; r < p->height; r++) {
        for (int c = 0; c < p->width; c++) {
            if (puzzle_is_block(p, r, c))
                continue;
            bool across = puzzle_is_block(p, r, c - 1) && !puzzle_is_block(p, r, c + 1);
            bool down = puzzle_is_block(p, r - 1, c) && !puzzle_is_block(p, r + 1, c);
            if (!across && !down)
                continue;
            p->numbers[cell_index(p, r, c)] = ++number;
            if (across)
                add_clue(p, number, DIR_ACROSS, r, c);
            if (down)
                add_clue(p, number, DIR_DOWN, r, c);
        }
    }
}

int clue_cell(const Puzzle *p, const Clue *clue, int i)
{
    return clue->dir == DIR_ACROSS ? cell_index(p, clue->row, clue->col + i)
                                   : cell_index(p, clue->row + i, clue->col);
}

bool clue_filled(const Puzzle *p, const Clue *clue)
{
    for (int i = 0; i < clue->len; i++)
        if (p->state[clue_cell(p, clue, i)] == CELL_EMPTY)
            return false;
    return true;
}

bool puzzle_locked(const Puzzle *p)
{
    return p->scrambled_tag != 0;
}

bool puzzle_full(const Puzzle *p)
{
    return !memchr(p->state, CELL_EMPTY, (size_t)(p->width * p->height));
}

bool puzzle_solved(const Puzzle *p)
{
    return !puzzle_locked(p)
        && memcmp(p->state, p->solution, (size_t)(p->width * p->height)) == 0;
}

int puzzle_check(Puzzle *p)
{
    int wrong = 0;
    for (int i = 0; i < p->width * p->height; i++) {
        if (p->state[i] == CELL_EMPTY || p->state[i] == p->solution[i])
            continue;
        p->marks[i] |= MARK_WRONG;
        wrong++;
    }
    return wrong;
}

void puzzle_reveal(Puzzle *p, int cell)
{
    if (p->state[cell] == p->solution[cell])
        return;
    p->state[cell] = p->solution[cell];
    p->marks[cell] = (uint8_t)((p->marks[cell] & MARK_CIRCLED) | MARK_REVEALED);
}

static uint64_t fnv1a(uint64_t h, const void *data, size_t n)
{
    const unsigned char *s = data;
    while (n--)
        h = (h ^ *s++) * 0x100000001b3u;
    return h;
}

uint64_t puzzle_hash(const Puzzle *p)
{
    uint64_t h = 0xcbf29ce484222325u;
    h = fnv1a(h, &p->width, sizeof p->width);
    h = fnv1a(h, p->solution, (size_t)(p->width * p->height));
    for (size_t i = 0; i < p->nclues; i++)
        h = fnv1a(h, p->clues[i].text, strlen(p->clues[i].text) + 1);
    return h;
}
