#include "config.h"
#include "json.h"

#include <stdlib.h>
#include <string.h>

constexpr int MAX_DEPTH = 64;

typedef struct {
    const char *p, *end;
    int depth;
} Parser;

static Json *parse_value(Parser *ps);

static void skip_space(Parser *ps)
{
    while (ps->p < ps->end && strchr(" \t\r\n", *ps->p) && *ps->p)
        ps->p++;
}

static bool accept(Parser *ps, char c)
{
    skip_space(ps);
    if (ps->p >= ps->end || *ps->p != c)
        return false;
    ps->p++;
    return true;
}

static bool parse_hex4(Parser *ps, unsigned *out)
{
    if (ps->end - ps->p < 4)
        return false;
    *out = 0;
    for (int i = 0; i < 4; i++) {
        char c = *ps->p++;
        unsigned d;
        if (c >= '0' && c <= '9')
            d = (unsigned)(c - '0');
        else if ((c | 32) >= 'a' && (c | 32) <= 'f')
            d = (unsigned)((c | 32) - 'a' + 10);
        else
            return false;
        *out = *out << 4 | d;
    }
    return true;
}

static char *parse_string(Parser *ps)
{
    if (!accept(ps, '"'))
        return nullptr;
    Buf b = {};
    buf_append(&b, "", 0);
    while (ps->p < ps->end) {
        char c = *ps->p++;
        if (c == '"')
            return b.data;
        if (c != '\\') {
            buf_append(&b, &c, 1);
            continue;
        }
        if (ps->p >= ps->end)
            break;
        c = *ps->p++;
        switch (c) {
        case 'n': c = '\n'; break;
        case 't': c = '\t'; break;
        case 'r': c = '\r'; break;
        case 'b': c = '\b'; break;
        case 'f': c = '\f'; break;
        case '"': case '\\': case '/': break;
        case 'u': {
            unsigned cp, lo;
            if (!parse_hex4(ps, &cp))
                goto fail;
            if (cp >= 0xD800 && cp < 0xDC00 && ps->end - ps->p >= 6
                && ps->p[0] == '\\' && ps->p[1] == 'u') {
                ps->p += 2;
                if (!parse_hex4(ps, &lo))
                    goto fail;
                cp = lo >= 0xDC00 && lo < 0xE000
                    ? 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00) : 0xFFFD;
            }
            if (cp == 0 || (cp >= 0xD800 && cp < 0xE000))
                cp = 0xFFFD;
            utf8_append(&b, cp);
            continue;
        }
        default:
            goto fail;
        }
        buf_append(&b, &c, 1);
    }
fail:
    buf_free(&b);
    return nullptr;
}

static void add_item(Json *parent, Json *item)
{
    parent->items = xrealloc(parent->items, (parent->count + 1) * sizeof *parent->items);
    parent->items[parent->count++] = item;
}

static bool parse_container(Parser *ps, Json *j, char close)
{
    if (accept(ps, close))
        return true;
    do {
        char *key = nullptr;
        if (j->type == JSON_OBJECT) {
            key = parse_string(ps);
            if (!key || !accept(ps, ':')) {
                free(key);
                return false;
            }
        }
        Json *item = parse_value(ps);
        if (!item) {
            free(key);
            return false;
        }
        item->key = key;
        add_item(j, item);
    } while (accept(ps, ','));
    return accept(ps, close);
}

static bool accept_word(Parser *ps, const char *word)
{
    size_t n = strlen(word);
    if ((size_t)(ps->end - ps->p) < n || memcmp(ps->p, word, n) != 0)
        return false;
    ps->p += n;
    return true;
}

static bool parse_number(Parser *ps, double *out)
{
    char tmp[64];
    size_t n = 0;
    while (ps->p + n < ps->end && n < sizeof tmp - 1 && ps->p[n]
           && strchr("+-0123456789.eE", ps->p[n])) {
        tmp[n] = ps->p[n];
        n++;
    }
    tmp[n] = '\0';
    char *stop;
    *out = strtod(tmp, &stop);
    if (n == 0 || *stop)
        return false;
    ps->p += n;
    return true;
}

static Json *parse_value(Parser *ps)
{
    skip_space(ps);
    if (ps->p >= ps->end || ps->depth >= MAX_DEPTH)
        return nullptr;
    ps->depth++;
    Json *j = xcalloc(1, sizeof *j);
    bool ok;
    switch (*ps->p) {
    case '{':
        ps->p++;
        j->type = JSON_OBJECT;
        ok = parse_container(ps, j, '}');
        break;
    case '[':
        ps->p++;
        j->type = JSON_ARRAY;
        ok = parse_container(ps, j, ']');
        break;
    case '"':
        j->type = JSON_STRING;
        ok = (j->string = parse_string(ps)) != nullptr;
        break;
    case 't':
        j->type = JSON_BOOL;
        j->number = 1;
        ok = accept_word(ps, "true");
        break;
    case 'f':
        j->type = JSON_BOOL;
        ok = accept_word(ps, "false");
        break;
    case 'n':
        ok = accept_word(ps, "null");
        break;
    default:
        j->type = JSON_NUMBER;
        ok = parse_number(ps, &j->number);
    }
    ps->depth--;
    if (!ok) {
        json_free(j);
        return nullptr;
    }
    return j;
}

Json *json_parse(const char *s, size_t n, const char **end)
{
    Parser ps = {.p = s, .end = s + n};
    Json *j = parse_value(&ps);
    if (j && end)
        *end = ps.p;
    return j;
}

void json_free(Json *j)
{
    if (!j)
        return;
    for (size_t i = 0; i < j->count; i++)
        json_free(j->items[i]);
    free(j->items);
    free(j->key);
    free(j->string);
    free(j);
}

const Json *json_get(const Json *obj, const char *key)
{
    if (!obj || obj->type != JSON_OBJECT)
        return nullptr;
    for (size_t i = 0; i < obj->count; i++)
        if (strcmp(obj->items[i]->key, key) == 0)
            return obj->items[i];
    return nullptr;
}

const char *json_get_string(const Json *obj, const char *key)
{
    const Json *j = json_get(obj, key);
    return j && j->type == JSON_STRING ? j->string : nullptr;
}

void json_append_quoted(Buf *b, const char *s)
{
    buf_puts(b, "\"");
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\')
            buf_printf(b, "\\%c", c);
        else if (c < 0x20)
            buf_printf(b, "\\u%04x", c);
        else
            buf_append(b, s, 1);
    }
    buf_puts(b, "\"");
}
