#include "config.h"
#include "ollama.h"
#include "json.h"

#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

constexpr size_t ENOUGH_ENTRIES = 24;
constexpr size_t REQUEST_ENTRIES = 18;      /* per round */
constexpr int MIN_ROUNDS = 2;
constexpr int MAX_ROUNDS = 4;
constexpr size_t MAX_REPLY = 1 << 20;

/* Tried in order when no model is given; they write the most accurate clues. */
static const char *const preferred[] = {"qwen3", "gemma3", "gemma2", "llama3.1", "qwen2.5",
                                        "mistral", "llama3.2"};

static char *base_url(void)
{
    const char *host = getenv("OLLAMA_HOST");
    if (!host || !*host)
        return xstrdup("http://127.0.0.1:11434");
    bool scheme = strstr(host, "://") != nullptr;
    const char *rest = scheme ? strstr(host, "://") + 3 : host;
    int skip = scheme ? (int)(rest - host) : 0;
    /* The variable doubles as the server's bind address, hence 0.0.0.0. */
    bool any = strncmp(rest, "0.0.0.0", 7) == 0;
    const char *name = any ? "127.0.0.1" : "", *tail = any ? rest + 7 : rest;
    size_t n = strcspn(tail, "/");
    bool port = memchr(tail, ':', n) != nullptr && (tail[0] != '[' || strstr(tail, "]:"));
    return xasprintf("%.*s%s%.*s%s", scheme ? skip : 7, scheme ? host : "http://", name,
                     (int)n, tail, port || scheme ? "" : ":11434");
}

/* ---- HTTP --------------------------------------------------------------- */

typedef struct {
    Buf pending;            /* incomplete line of the NDJSON stream */
    Buf reply;              /* text generated so far */
    char *error;
    bool streaming, tty;
    size_t base;            /* entries we already had */
} Stream;

static size_t count_words(const Buf *reply)
{
    size_t n = 0;
    for (const char *s = reply->data; s && (s = strstr(s, "\"word\"")); s++)
        n++;
    return n;
}

static void handle_line(Stream *st, const char *line, size_t n)
{
    Json *j = json_parse(line, n, nullptr);
    const char *text = json_get_string(j, "response"), *error = json_get_string(j, "error");
    if (text)
        buf_puts(&st->reply, text);
    if (error && !st->error)
        st->error = text_clean(error, strlen(error), false);
    json_free(j);
    if (st->tty && text)
        fprintf(stderr, "\r  %zu words so far...", st->base + count_words(&st->reply));
}

static size_t on_data(char *data, size_t size, size_t n, void *user)
{
    Stream *st = user;
    n *= size;
    buf_append(&st->pending, data, n);
    if (st->pending.len + st->reply.len > MAX_REPLY)
        return 0;
    if (!st->streaming)
        return n;
    size_t start = 0;
    for (char *nl; (nl = memchr(st->pending.data + start, '\n', st->pending.len - start));) {
        size_t end = (size_t)(nl - st->pending.data);
        handle_line(st, st->pending.data + start, end - start);
        start = end + 1;
    }
    st->pending.len -= start;
    memmove(st->pending.data, st->pending.data + start, st->pending.len + 1);
    return n;
}

static bool request(const char *path, const char *body, Stream *st, char **err)
{
    char *base = base_url(), *url = xasprintf("%s%s", base, path);
    char detail[CURL_ERROR_SIZE] = "";
    CURL *curl = curl_easy_init();
    if (!curl) {
        *err = xstrdup("cannot initialise libcurl");
        free(base);
        free(url);
        return false;
    }
    struct curl_slist *headers = curl_slist_append(nullptr, "Content-Type: application/json");
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, detail);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, st);
    if (body)
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
    else
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (st->streaming && st->pending.len)
        handle_line(st, st->pending.data, st->pending.len);
    if (st->tty)
        fputs("\r\033[K", stderr);
    bool ok = false;
    if (rc == CURLE_COULDNT_CONNECT || rc == CURLE_COULDNT_RESOLVE_HOST)
        *err = xasprintf("cannot reach Ollama at %s - is it running? (try: ollama serve)", base);
    else if (rc != CURLE_OK)
        *err = xasprintf("request to Ollama failed: %s", *detail ? detail : curl_easy_strerror(rc));
    else if (st->error)
        *err = xasprintf("Ollama: %s", st->error);
    else if (status != 200)
        *err = xasprintf("Ollama answered with HTTP status %ld", status);
    else
        ok = true;
    free(base);
    free(url);
    return ok;
}

static void stream_free(Stream *st)
{
    buf_free(&st->pending);
    buf_free(&st->reply);
    free(st->error);
}

/* ---- model choice ------------------------------------------------------- */

static char *pick_model(char **err)
{
    Stream st = {};
    char *found = nullptr;
    if (request("/api/tags", nullptr, &st, err)) {
        Json *j = json_parse(st.pending.data ? st.pending.data : "", st.pending.len, nullptr);
        const Json *models = json_get(j, "models");
        size_t n = models ? models->count : 0;
        for (size_t k = 0; k < sizeof preferred / sizeof *preferred && !found; k++)
            for (size_t i = 0; i < n && !found; i++) {
                const char *name = json_get_string(models->items[i], "name");
                size_t len = strlen(preferred[k]);
                if (name && strncmp(name, preferred[k], len) == 0
                    && (name[len] == ':' || !name[len]))
                    found = xstrdup(name);
            }
        for (size_t i = 0; i < n && !found; i++) {
            const char *name = json_get_string(models->items[i], "name");
            if (name && !strcasestr(name, "embed"))
                found = xstrdup(name);
        }
        json_free(j);
        if (!found)
            *err = xstrdup("Ollama has no models installed (try: ollama pull qwen3:8b)");
    }
    stream_free(&st);
    return found;
}

/* ---- generation --------------------------------------------------------- */

void ollama_parse_entries(const char *reply, size_t n, int max_len, EntryList *out)
{
    const char *s = reply, *end = reply + n;
    while (s < end && (s = memchr(s, '{', (size_t)(end - s)))) {
        const char *next = s + 1;
        if (next < end) {
            const char *after = nullptr;
            Json *j = json_parse(s, (size_t)(end - s), &after);
            const char *word = json_get_string(j, "word"), *clue = json_get_string(j, "clue");
            if (word && clue) {
                entries_add(out, word, clue, max_len);
                next = after;
            }
            json_free(j);
        }
        s = next;
    }
}

/* Left alone, models favour long words, which interlock poorly. Asking for
 * short and long ones in separate rounds gives a far better mix. */
static char *build_body(const char *theme, const char *model, int max_len, int round,
                        const EntryList *have)
{
    bool shorter = round % 2 == 0;
    int lo = shorter ? MIN_WORD : 6, hi = shorter ? 5 : max_len < 10 ? max_len : 10;
    Buf prompt = {};
    buf_printf(&prompt,
        "You are an expert crossword constructor. The puzzle's theme is \"%s\".\n"
        "List %zu different British English words strongly associated with that theme.\n"
        "Rules:\n"
        "- Use British English spelling and vocabulary in answers and clues (colour, not color; "
        "lorry, not truck).\n"
        "- Each answer is one single common word: letters only, no spaces, hyphens or acronyms.\n"
        "- Every answer has %d to %d letters%s.\n"
        "- Prefer nouns and base verbs; avoid words ending in -ing.\n"
        "- Do not repeat a word or use two forms of the same word.\n"
        "- Each clue is short, specific and factually correct, and matches the answer's part of "
        "speech and number.\n"
        "- A clue never contains its answer or a form of it.\n",
        theme, REQUEST_ENTRIES, lo, hi, shorter ? ": short, everyday words" : "");
    if (have->count) {
        buf_puts(&prompt, "- These words are already used, choose others: ");
        for (size_t i = 0; i < have->count; i++)
            buf_printf(&prompt, "%s%s", i ? ", " : "", have->items[i].word);
        buf_puts(&prompt, "\n");
    }

    Buf body = {};
    buf_puts(&body, "{\"model\":");
    json_append_quoted(&body, model);
    buf_puts(&body, ",\"prompt\":");
    json_append_quoted(&body, prompt.data);
    buf_printf(&body,
        ",\"stream\":true,\"think\":false,"
        "\"options\":{\"temperature\":0.8,\"num_predict\":3000,\"num_ctx\":4096},"
        "\"format\":{\"type\":\"object\",\"required\":[\"entries\"],\"properties\":{"
        "\"entries\":{\"type\":\"array\",\"minItems\":%zu,\"maxItems\":%zu,\"items\":{"
        "\"type\":\"object\",\"required\":[\"word\",\"clue\"],\"properties\":{"
        "\"word\":{\"type\":\"string\"},\"clue\":{\"type\":\"string\"}}}}}}}",
        REQUEST_ENTRIES, REQUEST_ENTRIES);
    buf_free(&prompt);
    return body.data;
}

char *ollama_parse_description(const char *reply, size_t n)
{
    Json *j = json_parse(reply, n, nullptr);
    const char *s = json_get_string(j, "description");
    char *text = nullptr;
    if (s) {
        s += strspn(s, " \t\r\n");
        size_t len = strlen(s);
        while (len && strchr(" \t\r\n", s[len - 1]))
            len--;
        if (len)
            text = text_clean(s, len, false);
    }
    json_free(j);
    return text;
}

/* Only a nicety, so any failure falls back to a plain sentence. */
static char *describe(const char *theme, const char *model)
{
    Buf prompt = {}, body = {};
    buf_printf(&prompt,
        "Write the description of a crossword puzzle whose theme is \"%s\".\n"
        "Rules:\n"
        "- One or two short sentences, at most 40 words, in British English.\n"
        "- Tell solvers what the theme covers, in an inviting tone.\n"
        "- Do not list or hint at particular answers, and do not mention the grid size, "
        "the difficulty or the number of clues.\n", theme);
    buf_puts(&body, "{\"model\":");
    json_append_quoted(&body, model);
    buf_puts(&body, ",\"prompt\":");
    json_append_quoted(&body, prompt.data);
    buf_puts(&body,
        ",\"stream\":true,\"think\":false,"
        "\"options\":{\"temperature\":0.7,\"num_predict\":300,\"num_ctx\":4096},"
        "\"format\":{\"type\":\"object\",\"required\":[\"description\"],\"properties\":{"
        "\"description\":{\"type\":\"string\"}}}}");
    Stream st = {.streaming = true};
    char *err = nullptr, *text = nullptr;
    if (request("/api/generate", body.data, &st, &err) && st.reply.len)
        text = ollama_parse_description(st.reply.data, st.reply.len);
    free(err);
    stream_free(&st);
    buf_free(&prompt);
    buf_free(&body);
    return text ? text : xasprintf("A crossword about %s.", theme);
}

bool ollama_entries(const char *theme, const char *model, int max_len, EntryList *out,
                    char **description, char **err)
{
    curl_global_init(CURL_GLOBAL_DEFAULT);
    char *name = model ? xstrdup(model) : pick_model(err);
    bool ok = name != nullptr;
    if (ok)
        fprintf(stderr, "Asking %s for words about \"%s\" (Ctrl-C to cancel)\n", name, theme);
    for (int round = 0; ok && round < MAX_ROUNDS
         && (round < MIN_ROUNDS || out->count < ENOUGH_ENTRIES); round++) {
        Stream st = {.streaming = true, .tty = isatty(STDERR_FILENO), .base = out->count};
        char *body = build_body(theme, name, max_len, round, out);
        ok = request("/api/generate", body, &st, err);
        if (ok && st.reply.len)
            ollama_parse_entries(st.reply.data, st.reply.len, max_len, out);
        free(body);
        stream_free(&st);
    }
    if (ok && out->count < 2) {
        *err = xasprintf("%s did not produce usable words; try another theme or --model", name);
        ok = false;
    } else if (!ok && out->count >= ENOUGH_ENTRIES / 3) {
        free(*err);                     /* a later round failed: use what we have */
        *err = nullptr;
        ok = true;
    }
    if (ok) {
        fputs("Writing a description...\n", stderr);
        *description = describe(theme, name);
    }
    free(name);
    curl_global_cleanup();
    return ok;
}
