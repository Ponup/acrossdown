#pragma once
#include <stddef.h>
#include <stdint.h>
#include "util.h"

typedef enum : uint8_t { DIR_ACROSS, DIR_DOWN } Dir;

/* Per-cell flags; the values are those of the .puz GEXT section. */
enum : uint8_t {
    MARK_WAS_WRONG = 0x10,
    MARK_WRONG     = 0x20,
    MARK_REVEALED  = 0x40,
    MARK_CIRCLED   = 0x80,
};

constexpr char CELL_BLOCK = '.';
constexpr char CELL_EMPTY = '-';

typedef struct {
    int number;
    Dir dir;
    int row, col, len;
    char *text;             /* UTF-8 */
} Clue;

typedef struct {
    int width, height;
    char *title, *author, *copyright, *notes;   /* UTF-8, never null */
    char *solution, *state; /* width*height cells */
    uint8_t *marks;
    int *numbers;           /* 0 when the cell has no number */
    int *clue_at[2];        /* per direction: index into clues, or -1 */
    Clue *clues;            /* in .puz order: by number, across before down */
    size_t nclues;
    long elapsed;           /* seconds played */

    /* Carried through so that a save is a faithful .puz file. */
    uint16_t kind, scrambled_cksum, scrambled_tag;
    Buf extra;              /* unrecognised sections, verbatim */
    bool checksum_ok;
} Puzzle;

/* A blank puzzle: every cell a block, empty strings. */
[[nodiscard]] Puzzle *puzzle_new(int width, int height);
void puzzle_free(Puzzle *p);
/* Derive numbers, clue_at and clues (with null text) from the solution. */
void puzzle_index(Puzzle *p);

static inline int cell_index(const Puzzle *p, int r, int c) { return r * p->width + c; }
bool puzzle_is_block(const Puzzle *p, int r, int c);
/* Offset i along a clue, as a cell index. */
int clue_cell(const Puzzle *p, const Clue *clue, int i);
bool clue_filled(const Puzzle *p, const Clue *clue);

/* True when the solution is encrypted and answers cannot be checked. */
bool puzzle_locked(const Puzzle *p);
bool puzzle_full(const Puzzle *p);
bool puzzle_solved(const Puzzle *p);
/* Flag wrong letters; returns how many there are. */
int puzzle_check(Puzzle *p);
void puzzle_reveal(Puzzle *p, int cell);
/* Stable identity of the puzzle, independent of progress. */
uint64_t puzzle_hash(const Puzzle *p);
