#pragma once
#include "puzzle.h"

/* Across Lite .puz reading and writing. On failure these return nullptr or
 * false and set `*err` to a message the caller frees. */
[[nodiscard]] Puzzle *puz_parse(const char *data, size_t n, char **err);
[[nodiscard]] Puzzle *puz_load(const char *path, char **err);
[[nodiscard]] Buf puz_serialize(const Puzzle *p);
/* Writes atomically: a failed save never damages an existing file. */
[[nodiscard]] bool puz_store(const Puzzle *p, const char *path, char **err);
/* True if the file starts with a .puz signature. */
bool puz_probe(const char *path);
