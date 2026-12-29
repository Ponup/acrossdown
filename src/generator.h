#pragma once
#include "puzzle.h"

typedef struct {
    char *word;             /* A-Z only */
    char *clue;             /* UTF-8 */
} Entry;

typedef struct {
    Entry *items;
    size_t count;
} EntryList;

constexpr int MIN_WORD = 3;
constexpr int MIN_GRID = 7;
constexpr int MAX_GRID = 25;

/* Validate and normalise a raw word and clue, then append them. Returns false
 * for anything unusable: odd characters, bad length, duplicates, or a clue
 * that gives the answer away. */
bool entries_add(EntryList *list, const char *word, const char *clue, int max_len);
void entries_free(EntryList *list);

/* Lay the words out as an interlocking crossword no larger than size x size.
 * Not every word is guaranteed to fit; nullptr if fewer than two do. */
[[nodiscard]] Puzzle *generate_layout(const EntryList *list, int size, unsigned seed,
                                      int budget_ms);
