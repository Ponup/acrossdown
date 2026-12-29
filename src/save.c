#include "config.h"
#include "save.h"
#include "puz.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char *save_dir(void)
{
    const char *xdg = getenv("XDG_DATA_HOME");
    if (xdg && *xdg == '/')
        return xasprintf("%s/acrossdown", xdg);
    const char *home = getenv("HOME");
    return xasprintf("%s/.local/share/acrossdown", home ? home : ".");
}

char *save_path(const Puzzle *p)
{
    char slug[33];
    size_t n = 0;
    for (const char *s = p->title; *s && n < sizeof slug - 1; s++) {
        if (isalnum((unsigned char)*s))
            slug[n++] = (char)tolower((unsigned char)*s);
        else if (n && slug[n - 1] != '-')
            slug[n++] = '-';
    }
    while (n && slug[n - 1] == '-')
        n--;
    slug[n] = '\0';
    char *dir = save_dir();
    char *path = xasprintf("%s/%s-%016" PRIx64 ".puz", dir, n ? slug : "puzzle", puzzle_hash(p));
    free(dir);
    return path;
}

char *save_latest(void)
{
    char *dir = save_dir(), *best = nullptr;
    struct timespec newest = {};
    DIR *d = opendir(dir);
    for (struct dirent *e; d && (e = readdir(d));) {
        size_t n = strlen(e->d_name);
        if (n < 5 || strcmp(e->d_name + n - 4, ".puz") != 0)
            continue;
        char *path = xasprintf("%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(path, &st) == 0 && S_ISREG(st.st_mode)
            && (!best || st.st_mtim.tv_sec > newest.tv_sec
                || (st.st_mtim.tv_sec == newest.tv_sec && st.st_mtim.tv_nsec > newest.tv_nsec))) {
            free(best);
            best = path;
            newest = st.st_mtim;
        } else {
            free(path);
        }
    }
    if (d)
        closedir(d);
    free(dir);
    return best;
}

static bool make_dirs(char *path)
{
    for (char *s = path + 1;; s++) {
        if (*s != '/' && *s)
            continue;
        char c = *s;
        *s = '\0';
        bool ok = mkdir(path, 0755) == 0 || errno == EEXIST || errno == EISDIR;
        *s = c;
        if (!ok)
            return false;
        if (!c)
            return true;
    }
}

bool save_store(const Puzzle *p, char **path, char **err)
{
    char *dir = save_dir();
    bool ok = make_dirs(dir);
    if (!ok)
        *err = xasprintf("cannot create %s: %s", dir, strerror(errno));
    free(dir);
    if (!ok)
        return false;
    *path = save_path(p);
    if (puz_store(p, *path, err))
        return true;
    free(*path);
    *path = nullptr;
    return false;
}
