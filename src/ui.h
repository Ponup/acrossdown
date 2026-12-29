#pragma once
#include "puzzle.h"

/* Play until the user quits. Takes ownership of the puzzle. `unsaved` marks a
 * puzzle that exists nowhere on disk yet. Returns the path of the last save
 * made, or nullptr; the caller frees it. */
[[nodiscard]] char *ui_play(Puzzle *p, bool unsaved, const char *notice);
