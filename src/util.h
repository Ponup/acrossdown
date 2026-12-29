#pragma once
#include <stddef.h>
#include <stdio.h>

/* Growable byte buffer; always NUL-terminated once anything is appended. */
typedef struct {
    char *data;
    size_t len, cap;
} Buf;

void buf_append(Buf *b, const void *data, size_t n);
void buf_puts(Buf *b, const char *s);
[[gnu::format(printf, 2, 3)]] void buf_printf(Buf *b, const char *fmt, ...);
void buf_free(Buf *b);

/* Allocation helpers that abort on failure. */
[[nodiscard]] void *xcalloc(size_t n, size_t size);
[[nodiscard]] void *xrealloc(void *p, size_t size);
[[nodiscard]] char *xstrdup(const char *s);
[[nodiscard]] char *xstrndup(const char *s, size_t n);
[[nodiscard, gnu::format(printf, 1, 2)]] char *xasprintf(const char *fmt, ...);

/* Decode one UTF-8 character. Returns its length, or 0 if malformed. */
size_t utf8_decode(const char *s, size_t n, unsigned *cp);
void utf8_append(Buf *b, unsigned cp);

/* Copy text as clean UTF-8: malformed bytes are read as Windows-1252 and
 * control characters (terminal escapes included) become spaces. */
[[nodiscard]] char *text_clean(const char *s, size_t n, bool keep_newlines);

/* One wrapped line: a byte range of the source string. */
typedef struct {
    size_t start, len;
} Span;

/* Word-wrap UTF-8 text to `width` columns; returns the number of lines
 * written to `out` (at most `max`, always at least one if max > 0). */
size_t text_wrap(const char *s, int width, Span *out, size_t max);
int text_width(const char *s, size_t n);
