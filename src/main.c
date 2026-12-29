#include "config.h"
#include "generator.h"
#include "ollama.h"
#include "puz.h"
#include "save.h"
#include "ui.h"

#include <getopt.h>
#include <locale.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void usage(FILE *out)
{
    fputs("Usage: acrossdown [OPTIONS] FILE.puz\n"
          "       acrossdown [OPTIONS] THEME...\n"
          "       acrossdown --resume\n"
          "\n"
          "Play a crossword from an Across Lite file, or have a local Ollama model\n"
          "write one about a theme, e.g.  acrossdown business and leadership\n"
          "\n"
          "  -a, --author NAME   author of the generated puzzle (default: Ollama)\n"
          "  -m, --model NAME    Ollama model (default: $OLLAMA_MODEL, else a suitable\n"
          "                      installed one)\n"
          "  -s, --size N        largest grid side for generated puzzles, 7-25 (default 15)\n"
          "  -o, --output FILE   write the generated puzzle to FILE instead of playing\n"
          "  -r, --resume        continue the most recently saved puzzle\n"
          "  -h, --help          show this help\n"
          "  -V, --version       show the version\n"
          "\n"
          "$OLLAMA_HOST selects the server (default 127.0.0.1:11434).\n", out);
}

[[gnu::format(printf, 1, 2)]]
static int fail(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("acrossdown: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    return EXIT_FAILURE;
}

static Puzzle *generate(const char *theme, const char *model, const char *author, int size,
                        char **err)
{
    EntryList list = {};
    Puzzle *p = nullptr;
    char *description = nullptr;
    if (ollama_entries(theme, model, size, &list, &description, err)) {
        fprintf(stderr, "Got %zu words, laying out the grid...\n", list.count);
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        p = generate_layout(&list, size, (unsigned)(ts.tv_nsec ^ ts.tv_sec), 700);
        if (p) {
            free(p->title);
            free(p->author);
            free(p->notes);
            p->title = xstrdup(theme);
            p->author = text_clean(author, strlen(author), false);
            p->notes = description;
            description = nullptr;
        } else {
            *err = xstrdup("the generated words do not interlock; please try again");
        }
    }
    free(description);
    entries_free(&list);
    return p;
}

static bool is_puzzle_path(const char *arg)
{
    size_t n = strlen(arg);
    if (n > 4 && strcasecmp(arg + n - 4, ".puz") == 0)
        return true;
    struct stat st;
    return stat(arg, &st) == 0 && S_ISREG(st.st_mode) && puz_probe(arg);
}

int main(int argc, char **argv)
{
    setlocale(LC_ALL, "");
    static const struct option options[] = {
        {"author", required_argument, nullptr, 'a'},
        {"model", required_argument, nullptr, 'm'},
        {"size", required_argument, nullptr, 's'},
        {"output", required_argument, nullptr, 'o'},
        {"resume", no_argument, nullptr, 'r'},
        {"help", no_argument, nullptr, 'h'},
        {"version", no_argument, nullptr, 'V'},
        {},
    };
    const char *model = getenv("OLLAMA_MODEL"), *output = nullptr, *author = nullptr;
    int size = 15;
    bool resume = false;
    if (model && !*model)
        model = nullptr;
    for (int opt; (opt = getopt_long(argc, argv, "a:m:s:o:rhV", options, nullptr)) != -1;) {
        switch (opt) {
        case 'a': author = optarg; break;
        case 'm': model = optarg; break;
        case 'o': output = optarg; break;
        case 'r': resume = true; break;
        case 's': {
            char *end;
            long v = strtol(optarg, &end, 10);
            if (*end || v < MIN_GRID || v > MAX_GRID)
                return fail("--size must be between %d and %d", MIN_GRID, MAX_GRID);
            size = (int)v;
            break;
        }
        case 'h': usage(stdout); return EXIT_SUCCESS;
        case 'V': puts(PACKAGE_STRING); return EXIT_SUCCESS;
        default: usage(stderr); return 2;
        }
    }
    if (resume ? optind < argc : optind == argc) {
        usage(stderr);
        return 2;
    }

    char *err = nullptr, *path = nullptr;
    if (resume) {
        path = save_latest();
        if (!path)
            return fail("there is no saved puzzle to resume");
    } else if (argc - optind == 1 && is_puzzle_path(argv[optind])) {
        path = xstrdup(argv[optind]);
    }
    if (path && output)
        return fail("--output only applies to generated puzzles");
    if (path && author)
        return fail("--author only applies to generated puzzles");
    if (!output && (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)))
        return fail("playing needs an interactive terminal");

    Puzzle *p;
    const char *notice = nullptr;
    if (path) {
        p = puz_load(path, &err);
        if (!p)
            return fail("%s: %s", path, err);
        if (!p->checksum_ok)
            notice = "Warning: the file's checksum doesn't match; it may be damaged.";
        else if (puzzle_locked(p))
            notice = "This puzzle's solution is locked: checking and revealing are off.";
        else if (resume)
            notice = "Progress restored. Press F1 for help.";
    } else {
        Buf theme = {};
        for (int i = optind; i < argc; i++)
            buf_printf(&theme, "%s%s", i > optind ? " " : "", argv[i]);
        char *clean = text_clean(theme.data, theme.len, false);
        buf_free(&theme);
        if (!clean[strspn(clean, " ")])
            return fail("the theme is empty");
        p = generate(clean, model, author ? author : "Ollama", size, &err);
        free(clean);
        if (!p)
            return fail("%s", err);
    }

    if (output) {
        bool ok = puz_store(p, output, &err);
        if (!ok)
            fail("%s: %s", output, err);
        else
            printf("Wrote %s (%zu words)\n", output, p->nclues);
        free(err);
        puzzle_free(p);
        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    char *saved = ui_play(p, path == nullptr, notice);
    if (saved)
        printf("Progress saved in %s\nContinue with: acrossdown --resume\n", saved);
    free(saved);
    free(path);
    return EXIT_SUCCESS;
}
