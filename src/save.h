#pragma once
#include "puzzle.h"

/* Progress is stored as ordinary .puz files, one per puzzle, under
 * $XDG_DATA_HOME/acrossdown (default ~/.local/share/acrossdown).
 * Returned paths and `*err` are freed by the caller. */
[[nodiscard]] char *save_path(const Puzzle *p);
/* Most recently written save, or nullptr if there is none. */
[[nodiscard]] char *save_latest(void);
[[nodiscard]] bool save_store(const Puzzle *p, char **path, char **err);
