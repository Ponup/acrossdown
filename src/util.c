#include "config.h"
#include "util.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

[[noreturn]] static void out_of_memory(void)
{
    fputs("acrossdown: out of memory\n", stderr);
    abort();
}

void *xcalloc(size_t n, size_t size)
{
    void *p = calloc(n ? n : 1, size ? size : 1);
    if (!p)
        out_of_memory();
    return p;
}

void *xrealloc(void *p, size_t size)
{
    p = realloc(p, size ? size : 1);
    if (!p)
        out_of_memory();
    return p;
}

char *xstrdup(const char *s)
{
    return xstrndup(s, strlen(s));
}

char *xstrndup(const char *s, size_t n)
{
    char *p = strndup(s, n);
    if (!p)
        out_of_memory();
    return p;
}

char *xasprintf(const char *fmt, ...)
{
    char *s = nullptr;
    va_list ap;
    va_start(ap, fmt);
    int n = vasprintf(&s, fmt, ap);
    va_end(ap);
    if (n < 0)
        out_of_memory();
    return s;
}

void buf_append(Buf *b, const void *data, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        b->cap = (b->len + n + 1) * 2;
        b->data = xrealloc(b->data, b->cap);
    }
    if (n)
        memcpy(b->data + b->len, data, n);
    b->len += n;
    b->data[b->len] = '\0';
}

void buf_puts(Buf *b, const char *s)
{
    buf_append(b, s, strlen(s));
}

void buf_printf(Buf *b, const char *fmt, ...)
{
    char *s = nullptr;
    va_list ap;
    va_start(ap, fmt);
    int n = vasprintf(&s, fmt, ap);
    va_end(ap);
    if (n < 0)
        out_of_memory();
    buf_append(b, s, (size_t)n);
    free(s);
}

void buf_free(Buf *b)
{
    free(b->data);
    *b = (Buf){};
}

size_t utf8_decode(const char *str, size_t n, unsigned *cp)
{
    const unsigned char *s = (const unsigned char *)str;
    if (n == 0)
        return 0;
    if (s[0] < 0x80) {
        *cp = s[0];
        return 1;
    }
    size_t len;
    unsigned c, min;
    if ((s[0] & 0xE0) == 0xC0)
        len = 2, c = s[0] & 0x1F, min = 0x80;
    else if ((s[0] & 0xF0) == 0xE0)
        len = 3, c = s[0] & 0x0F, min = 0x800;
    else if ((s[0] & 0xF8) == 0xF0)
        len = 4, c = s[0] & 0x07, min = 0x10000;
    else
        return 0;
    if (n < len)
        return 0;
    for (size_t i = 1; i < len; i++) {
        if ((s[i] & 0xC0) != 0x80)
            return 0;
        c = c << 6 | (s[i] & 0x3F);
    }
    if (c < min || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000))
        return 0;
    *cp = c;
    return len;
}

void utf8_append(Buf *b, unsigned c)
{
    char o[4];
    size_t n;
    if (c < 0x80) {
        o[0] = (char)c;
        n = 1;
    } else if (c < 0x800) {
        o[0] = (char)(0xC0 | c >> 6);
        o[1] = (char)(0x80 | (c & 0x3F));
        n = 2;
    } else if (c < 0x10000) {
        o[0] = (char)(0xE0 | c >> 12);
        o[1] = (char)(0x80 | (c >> 6 & 0x3F));
        o[2] = (char)(0x80 | (c & 0x3F));
        n = 3;
    } else {
        o[0] = (char)(0xF0 | c >> 18);
        o[1] = (char)(0x80 | (c >> 12 & 0x3F));
        o[2] = (char)(0x80 | (c >> 6 & 0x3F));
        o[3] = (char)(0x80 | (c & 0x3F));
        n = 4;
    }
    buf_append(b, o, n);
}

/* Windows-1252 0x80..0x9F; the rest of the code page matches Latin-1. */
static const unsigned short cp1252[32] = {
    0x20AC, '?',    0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, '?',    0x017D, '?',
    '?',    0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, '?',    0x017E, 0x0178,
};

char *text_clean(const char *s, size_t n, bool keep_newlines)
{
    Buf b = {};
    buf_append(&b, "", 0);
    for (size_t i = 0; i < n;) {
        unsigned c;
        size_t len = utf8_decode(s + i, n - i, &c);
        if (len == 0) {
            c = (unsigned char)s[i];
            if (c >= 0x80 && c < 0xA0)
                c = cp1252[c - 0x80];
            len = 1;
        }
        i += len;
        if (c < 0x20 || (c >= 0x7F && c < 0xA0))
            c = c == '\n' && keep_newlines ? '\n' : ' ';
        utf8_append(&b, c);
    }
    return b.data;
}

static int char_width(unsigned cp)
{
    int w = wcwidth((wchar_t)cp);
    return w < 0 ? 0 : w;
}

int text_width(const char *s, size_t n)
{
    int w = 0;
    for (size_t i = 0; i < n;) {
        unsigned cp;
        size_t len = utf8_decode(s + i, n - i, &cp);
        if (len == 0)
            len = 1, cp = '?';
        w += char_width(cp);
        i += len;
    }
    return w;
}

size_t text_wrap(const char *s, int width, Span *out, size_t max)
{
    size_t n = strlen(s), count = 0, start = 0;
    if (width < 1)
        width = 1;
    while (count < max) {
        size_t i = start, space = 0;
        int w = 0;
        bool have_space = false;
        while (i < n && s[i] != '\n') {
            unsigned cp;
            size_t len = utf8_decode(s + i, n - i, &cp);
            if (len == 0)
                len = 1, cp = '?';
            if (cp == ' ')
                space = i, have_space = true;
            w += char_width(cp);
            if (w > width && i > start)
                break;
            i += len;
        }
        size_t end = i, next = i;
        if (i < n && s[i] == '\n')
            next = i + 1;
        else if (i < n && have_space && space > start)
            end = space, next = space + 1;
        out[count++] = (Span){start, end - start};
        if (next >= n)
            break;
        start = next;
    }
    return count;
}
