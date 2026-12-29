#pragma once
#include "generator.h"

/* Ask Ollama for words and clues on a theme, reporting progress on stderr.
 * `model` may be null to pick an installed one. Returns false and sets `*err`
 * (freed by the caller) on failure. On success `*description` is a short blurb
 * for solvers, freed by the caller; a plain one is used if the model fails. */
[[nodiscard]] bool ollama_entries(const char *theme, const char *model, int max_len,
                                  EntryList *out, char **description, char **err);
/* Parse a model reply, salvaging complete entries even if it was cut short. */
void ollama_parse_entries(const char *reply, size_t n, int max_len, EntryList *out);
/* The description in a model reply, or null if there is no usable one. */
[[nodiscard]] char *ollama_parse_description(const char *reply, size_t n);
