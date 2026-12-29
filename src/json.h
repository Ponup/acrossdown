#pragma once
#include <stddef.h>
#include "util.h"

typedef enum { JSON_NULL, JSON_BOOL, JSON_NUMBER, JSON_STRING, JSON_ARRAY, JSON_OBJECT } JsonType;

typedef struct Json {
    JsonType type;
    char *key;              /* set when this value is an object member */
    char *string;
    double number;          /* also 0/1 for booleans */
    struct Json **items;
    size_t count;
} Json;

/* Parse one JSON value at the start of `s`. On success `*end` (if given)
 * points just past it. Returns nullptr if malformed. */
[[nodiscard]] Json *json_parse(const char *s, size_t n, const char **end);
void json_free(Json *j);

const Json *json_get(const Json *obj, const char *key);
/* String member of an object, or nullptr when missing or another type. */
const char *json_get_string(const Json *obj, const char *key);
void json_append_quoted(Buf *b, const char *s);
