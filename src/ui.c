#include "config.h"
#include "ui.h"
#include "puz.h"
#include "save.h"

#include <curses.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

constexpr int KEY_ESCAPE = 27;
constexpr int TICK_MS = 250;
constexpr int GRID_TOP = 4;         /* title, two clue lines, spacer */
constexpr int FOOTER = 2;           /* message, key hints */
constexpr int MIN_LIST = 22;        /* narrowest useful clue list */
constexpr size_t MAX_LINES = 256;

/* ---- colours ------------------------------------------------------------ */

typedef enum { BG_PAPER, BG_SHADE, BG_WORD, BG_CURSOR, BG_COUNT } CellBg;
typedef enum { FG_LETTER, FG_WRONG, FG_REVEALED, FG_FAINT, FG_COUNT } CellFg;

enum {
    PAIR_CELLS = 1,
    PAIR_BLOCK = PAIR_CELLS + BG_COUNT * FG_COUNT,
    PAIR_TITLE, PAIR_CLUE, PAIR_HEADING, PAIR_CURRENT, PAIR_CROSS, PAIR_DONE,
    PAIR_KEYS, PAIR_INFO, PAIR_GOOD, PAIR_WARN, PAIR_POPUP,
};

static void init_colors(void)
{
    if (!has_colors())
        return;
    start_color();
    use_default_colors();
    bool rich = COLORS >= 256;
    const short bg[BG_COUNT] = {
        rich ? 255 : COLOR_WHITE, rich ? 253 : COLOR_WHITE,
        rich ? 153 : COLOR_CYAN, rich ? 220 : COLOR_YELLOW,
    };
    const short fg[FG_COUNT] = {
        rich ? 17 : COLOR_BLACK, rich ? 160 : COLOR_RED,
        rich ? 28 : COLOR_BLUE, rich ? 244 : COLOR_BLACK,
    };
    for (int b = 0; b < BG_COUNT; b++)
        for (int f = 0; f < FG_COUNT; f++)
            init_pair((short)(PAIR_CELLS + b * FG_COUNT + f), fg[f], bg[b]);
    /* On cyan/yellow/blue, mid-grey numbers are too weak. */
    if (rich) {
        init_pair(PAIR_CELLS + BG_WORD * FG_COUNT + FG_FAINT, 240, bg[BG_WORD]);
        init_pair(PAIR_CELLS + BG_CURSOR * FG_COUNT + FG_FAINT, 238, bg[BG_CURSOR]);
    }
    init_pair(PAIR_BLOCK, rich ? 240 : COLOR_BLACK, rich ? 236 : COLOR_BLACK);
    init_pair(PAIR_TITLE, rich ? 231 : COLOR_WHITE, rich ? 25 : COLOR_BLUE);
    init_pair(PAIR_CLUE, rich ? 220 : COLOR_YELLOW, -1);
    init_pair(PAIR_HEADING, rich ? 75 : COLOR_CYAN, -1);
    init_pair(PAIR_CURRENT, rich ? 17 : COLOR_BLACK, rich ? 153 : COLOR_CYAN);
    init_pair(PAIR_CROSS, rich ? 220 : COLOR_YELLOW, -1);
    init_pair(PAIR_DONE, rich ? 244 : COLOR_GREEN, -1);
    init_pair(PAIR_KEYS, rich ? 250 : COLOR_WHITE, rich ? 236 : COLOR_BLACK);
    init_pair(PAIR_INFO, rich ? 117 : COLOR_CYAN, -1);
    init_pair(PAIR_GOOD, rich ? 114 : COLOR_GREEN, -1);
    init_pair(PAIR_WARN, rich ? 209 : COLOR_RED, -1);
    init_pair(PAIR_POPUP, rich ? 254 : COLOR_WHITE, rich ? 24 : COLOR_BLUE);
}

static attr_t cell_attr(CellBg bg, CellFg fg)
{
    return COLOR_PAIR(PAIR_CELLS + (int)bg * FG_COUNT + (int)fg);
}

/* ---- game state --------------------------------------------------------- */

typedef enum { CONFIRM_NONE, CONFIRM_QUIT, CONFIRM_LOAD, CONFIRM_LOAD_LATEST } Confirm;
typedef enum { POPUP_NONE, POPUP_HELP, POPUP_INFO, POPUP_SOLVED } Popup;

typedef struct {
    Puzzle *p;
    int row, col;
    Dir dir;
    bool dirty, solved, quit;
    Confirm confirm;
    Popup popup;
    int message_pair;
    char message[256];
    char *saved_path;
    time_t last_tick;
} Game;

[[gnu::format(printf, 3, 4)]]
static void say(Game *g, int pair, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g->message, sizeof g->message, fmt, ap);
    va_end(ap);
    g->message_pair = pair;
}

static int cursor_cell(const Game *g)
{
    return cell_index(g->p, g->row, g->col);
}

static int clue_index(const Game *g, Dir dir)
{
    return g->p->clue_at[dir][cursor_cell(g)];
}

/* Clue under the cursor in the playing direction; null only for a cell that
 * belongs to no word at all. */
static const Clue *current_clue(const Game *g)
{
    int i = clue_index(g, g->dir);
    return i < 0 ? nullptr : &g->p->clues[i];
}

static const char *dir_name(Dir d)
{
    return d == DIR_ACROSS ? "Across" : "Down";
}

static void fix_direction(Game *g)
{
    if (clue_index(g, g->dir) < 0 && clue_index(g, !g->dir) >= 0)
        g->dir = !g->dir;
}

static void go_to_cell(Game *g, int cell)
{
    g->row = cell / g->p->width;
    g->col = cell % g->p->width;
    fix_direction(g);
}

static void go_to_clue(Game *g, int i)
{
    const Clue *c = &g->p->clues[i];
    int target = clue_cell(g->p, c, 0);
    for (int k = 0; k < c->len; k++) {
        int cell = clue_cell(g->p, c, k);
        if (g->p->state[cell] == CELL_EMPTY) {
            target = cell;
            break;
        }
    }
    g->dir = c->dir;
    go_to_cell(g, target);
}

static void go_to_start(Game *g)
{
    for (int d = 0; d < 2; d++)
        for (size_t i = 0; i < g->p->nclues; i++)
            if (g->p->clues[i].dir == d && !clue_filled(g->p, &g->p->clues[i])) {
                go_to_clue(g, (int)i);
                return;
            }
    go_to_clue(g, 0);
}

static void move_cursor(Game *g, int dr, int dc)
{
    int r = g->row + dr, c = g->col + dc;
    while (r >= 0 && c >= 0 && r < g->p->height && c < g->p->width) {
        if (!puzzle_is_block(g->p, r, c)) {
            go_to_cell(g, cell_index(g->p, r, c));
            return;
        }
        r += dr;
        c += dc;
    }
}

/* Offset of the cursor along its word. */
static int word_offset(const Game *g, const Clue *c)
{
    return c->dir == DIR_ACROSS ? g->col - c->col : g->row - c->row;
}

static void step_in_word(Game *g, int delta)
{
    const Clue *c = current_clue(g);
    if (!c)
        return;
    int i = word_offset(g, c) + delta;
    if (i >= 0 && i < c->len)
        go_to_cell(g, clue_cell(g->p, c, i));
}

/* Next/previous clue, walking all across clues and then all down clues. */
static void cycle_clue(Game *g, int delta)
{
    const Puzzle *p = g->p;
    int n = (int)p->nclues, i = clue_index(g, g->dir);
    if (i < 0)
        return;
    Dir dir = g->dir;
    for (int seen = 0; seen < 2 * n + 2; seen++) {
        i += delta;
        if (i < 0 || i >= n) {
            i = i < 0 ? n : -1;
            dir = !dir;
            continue;
        }
        if (p->clues[i].dir == dir)
            break;
    }
    if (i >= 0 && i < n)
        go_to_clue(g, i);
}

static void check_finished(Game *g)
{
    if (g->solved || !puzzle_full(g->p))
        return;
    if (puzzle_solved(g->p)) {
        g->solved = true;
        g->popup = POPUP_SOLVED;
        say(g, PAIR_GOOD, "Solved!");
    } else if (puzzle_locked(g->p)) {
        say(g, PAIR_INFO, "Grid full. This puzzle's solution is locked, so it can't be checked.");
    } else {
        say(g, PAIR_WARN, "Grid full, but something isn't right. F2 marks the wrong letters.");
    }
}

/* Letters that are known to be right stay put. */
static bool cell_fixed(const Game *g)
{
    return g->solved || g->p->marks[cursor_cell(g)] & MARK_REVEALED;
}

static void set_cell(Game *g, char ch)
{
    int cell = cursor_cell(g);
    uint8_t *mark = &g->p->marks[cell];
    if (cell_fixed(g) || g->p->state[cell] == ch)
        return;
    if (*mark & MARK_WRONG)
        *mark = (uint8_t)((*mark & ~MARK_WRONG) | MARK_WAS_WRONG);
    g->p->state[cell] = ch;
    g->dirty = true;
}

static void type_letter(Game *g, char ch)
{
    set_cell(g, ch);
    step_in_word(g, 1);
    check_finished(g);
}

static void backspace(Game *g)
{
    if (g->p->state[cursor_cell(g)] == CELL_EMPTY || cell_fixed(g))
        step_in_word(g, -1);
    set_cell(g, CELL_EMPTY);
}

static void check_grid(Game *g)
{
    if (puzzle_locked(g->p)) {
        say(g, PAIR_WARN, "This puzzle's solution is locked, so answers can't be checked.");
        return;
    }
    int wrong = puzzle_check(g->p);
    if (wrong) {
        g->dirty = true;
        say(g, PAIR_WARN, "%d wrong letter%s, marked in red.", wrong, wrong == 1 ? "" : "s");
    } else {
        say(g, PAIR_GOOD, "No mistakes so far.");
    }
}

static void reveal(Game *g, bool whole_word)
{
    const Clue *c = current_clue(g);
    if (puzzle_locked(g->p)) {
        say(g, PAIR_WARN, "This puzzle's solution is locked, so it can't be revealed.");
        return;
    }
    if (g->solved)
        return;
    if (whole_word && c)
        for (int i = 0; i < c->len; i++)
            puzzle_reveal(g->p, clue_cell(g->p, c, i));
    else
        puzzle_reveal(g->p, cursor_cell(g));
    g->dirty = true;
    check_finished(g);
}

/* ---- saving and loading ------------------------------------------------- */

static void save_progress(Game *g)
{
    char *path = nullptr, *err = nullptr;
    if (save_store(g->p, &path, &err)) {
        free(g->saved_path);
        g->saved_path = path;
        g->dirty = false;
        say(g, PAIR_GOOD, "Progress saved. F6 restores it.");
    } else {
        say(g, PAIR_WARN, "Save failed: %s", err);
        free(err);
    }
}

static void load_from(Game *g, const char *path)
{
    char *err = nullptr;
    Puzzle *p = puz_load(path, &err);
    if (!p) {
        say(g, PAIR_WARN, "Load failed: %s", err);
        free(err);
        return;
    }
    puzzle_free(g->p);
    g->p = p;
    g->dirty = false;
    g->solved = puzzle_solved(p);
    g->dir = DIR_ACROSS;
    go_to_start(g);
    say(g, PAIR_GOOD, "Progress loaded.");
}

static void load_progress(Game *g, Confirm confirmed)
{
    char *err = nullptr;
    char *path = save_path(g->p);
    if (puz_probe(path)) {
        if (g->dirty && confirmed != CONFIRM_LOAD) {
            g->confirm = CONFIRM_LOAD;
            say(g, PAIR_WARN, "Loading replaces your unsaved letters. Press F6 again to load.");
        } else {
            load_from(g, path);
        }
        free(path);
        return;
    }
    free(path);

    /* Nothing for this puzzle: offer the latest save of any other. */
    path = save_latest();
    Puzzle *other = path ? puz_load(path, &err) : nullptr;
    free(err);
    if (!other) {
        say(g, PAIR_INFO, "No saved progress yet. F5 saves.");
    } else if (confirmed == CONFIRM_LOAD_LATEST) {
        load_from(g, path);
    } else {
        g->confirm = CONFIRM_LOAD_LATEST;
        say(g, PAIR_WARN, "No save for this puzzle. Press F6 again to switch to \"%.80s\"%s.",
            *other->title ? other->title : "Untitled",
            g->dirty ? " and lose this one" : "");
    }
    puzzle_free(other);
    free(path);
}

/* ---- drawing ------------------------------------------------------------ */

/* Print at most `width` columns of UTF-8 text; returns columns used. */
static int put_text(int y, int x, const char *s, size_t n, int width)
{
    int w = 0;
    size_t i = 0;
    while (i < n) {
        unsigned cp;
        size_t len = utf8_decode(s + i, n - i, &cp);
        if (len == 0)
            break;
        int cw = text_width(s + i, len);
        if (w + cw > width)
            break;
        w += cw;
        i += len;
    }
    if (w > 0 && y >= 0 && y < LINES)
        mvaddnstr(y, x, s, (int)i);
    return w;
}

static void fill(int y, int x, int width)
{
    if (width > 0)
        mvhline(y, x, ' ', width);
}

typedef struct {
    bool boxed;             /* bordered 4x2 cells, or compact one-line cells */
    int cell_w, cell_h;
    int rows, cols;         /* grid cells that fit on screen */
    int top, left;          /* first visible grid cell */
    int width, height;      /* screen size of the visible grid */
} View;

static int scroll_to(int cursor, int visible, int total)
{
    int off = cursor - visible / 2;
    if (off > total - visible)
        off = total - visible;
    return off < 0 ? 0 : off;
}

static View make_view(const Game *g)
{
    const Puzzle *p = g->p;
    int room_h = LINES - GRID_TOP - FOOTER, room_w = COLS - 2;
    View v = {.boxed = true, .cell_w = 4, .cell_h = 2};
    int top_number = p->clues[p->nclues - 1].number;
    if (p->height * 2 + 1 > room_h || p->width * 4 + 1 + 2 + MIN_LIST > room_w) {
        v.boxed = false;
        v.cell_w = top_number > 99 ? 4 : 3;
        v.cell_h = 1;
    }
    v.rows = (room_h - v.boxed) / v.cell_h;
    v.cols = (room_w - v.boxed) / v.cell_w;
    if (v.rows > p->height) v.rows = p->height;
    if (v.cols > p->width) v.cols = p->width;
    v.top = scroll_to(g->row, v.rows, p->height);
    v.left = scroll_to(g->col, v.cols, p->width);
    v.width = v.cols * v.cell_w + v.boxed;
    v.height = v.rows * v.cell_h + v.boxed;
    return v;
}

static CellBg cell_background(const Game *g, const View *v, int r, int c)
{
    int cell = cell_index(g->p, r, c), clue = clue_index(g, g->dir);
    if (r == g->row && c == g->col)
        return BG_CURSOR;
    if (clue >= 0 && g->p->clue_at[g->dir][cell] == clue)
        return BG_WORD;
    return !v->boxed && (r + c) % 2 ? BG_SHADE : BG_PAPER;
}

static void draw_letter(const Puzzle *p, int cell, int y, int x, CellBg bg)
{
    uint8_t mark = p->marks[cell];
    CellFg fg = mark & MARK_WRONG ? FG_WRONG : mark & MARK_REVEALED ? FG_REVEALED : FG_LETTER;
    attrset(cell_attr(bg, fg) | A_BOLD);
    if (p->state[cell] == CELL_EMPTY) {
        mvaddch(y, x, mark & MARK_CIRCLED ? '_' : ' ');
        return;
    }
    if (mark & MARK_CIRCLED)
        attron(A_UNDERLINE);
    char *s = text_clean(&p->state[cell], 1, false);
    mvaddstr(y, x, s);
    free(s);
}

static void draw_compact(const Game *g, const View *v, int y0, int x0)
{
    const Puzzle *p = g->p;
    for (int i = 0; i < v->rows; i++) {
        for (int j = 0; j < v->cols; j++) {
            int r = v->top + i, c = v->left + j, x = x0 + j * v->cell_w;
            if (puzzle_is_block(p, r, c)) {
                attrset(COLOR_PAIR(PAIR_BLOCK));
                fill(y0 + i, x, v->cell_w);
                continue;
            }
            int cell = cell_index(p, r, c), digits = v->cell_w - 1;
            CellBg bg = cell_background(g, v, r, c);
            attrset(cell_attr(bg, FG_FAINT));
            if (p->numbers[cell])
                mvprintw(y0 + i, x, "%*d", digits, p->numbers[cell]);
            else
                fill(y0 + i, x, digits);
            draw_letter(p, cell, y0 + i, x + digits, bg);
        }
    }
}

/* Junction glyph by which arms are present: up 1, right 2, down 4, left 8. */
static const char *const junction[16] = {
    " ", "│", "─", "└", "│", "│", "┌", "├", "─", "┘", "─", "┴", "┐", "┤", "┬", "┼",
};

static void draw_boxed(const Game *g, const View *v, int y0, int x0)
{
    const Puzzle *p = g->p;
    attr_t line = cell_attr(BG_PAPER, FG_FAINT), dark = COLOR_PAIR(PAIR_BLOCK);
    for (int i = 0; i <= v->rows; i++) {
        for (int j = 0; j <= v->cols; j++) {
            int r = v->top + i, c = v->left + j, y = y0 + i * 2, x = x0 + j * 4;
            bool here = !puzzle_is_block(p, r, c), above = !puzzle_is_block(p, r - 1, c);
            bool before = !puzzle_is_block(p, r, c - 1), diag = !puzzle_is_block(p, r - 1, c - 1);
            unsigned arms = (unsigned)((above || diag) | (above || here) << 1
                                       | (here || before) << 2 | (before || diag) << 3);
            attrset(arms ? line : dark);
            mvaddstr(y, x, junction[arms]);
            if (j < v->cols) {
                attrset(here || above ? line : dark);
                addstr(here || above ? "───" : "   ");
                int number = here && i < v->rows ? p->numbers[cell_index(p, r, c)] : 0;
                if (number) {
                    attrset(cell_attr(BG_PAPER, FG_LETTER));
                    mvprintw(y, x + 1, "%d", number);
                }
            }
            if (i == v->rows)
                continue;
            attrset(here || before ? line : dark);
            mvaddstr(y + 1, x, here || before ? "│" : " ");
            if (j == v->cols)
                continue;
            CellBg bg = here ? cell_background(g, v, r, c) : BG_PAPER;
            attrset(here ? cell_attr(bg, FG_LETTER) : dark);
            fill(y + 1, x + 1, 3);
            if (here)
                draw_letter(p, cell_index(p, r, c), y + 1, x + 2, bg);
        }
    }
}

static void draw_clue_list(const Game *g, Dir dir, int y, int x, int h, int w)
{
    const Puzzle *p = g->p;
    if (h < 2)
        return;
    attrset(COLOR_PAIR(PAIR_HEADING) | A_BOLD);
    put_text(y, x, dir_name(dir), strlen(dir_name(dir)), w);
    y++;
    h--;

    constexpr int INDENT = 4;
    int selected = clue_index(g, dir), text_w = w - INDENT, total = 0, focus = 0;
    static Span lines[MAX_LINES];
    for (size_t i = 0; i < p->nclues; i++) {
        if (p->clues[i].dir != dir)
            continue;
        if ((int)i == selected)
            focus = total;
        total += (int)text_wrap(p->clues[i].text, text_w, lines, MAX_LINES);
    }
    int offset = scroll_to(focus + h / 6, h, total), at = -offset;
    for (size_t i = 0; i < p->nclues && at < h; i++) {
        const Clue *c = &p->clues[i];
        if (c->dir != dir)
            continue;
        int n = (int)text_wrap(c->text, text_w, lines, MAX_LINES);
        attr_t attr = A_NORMAL;
        if ((int)i == selected)
            attr = dir == g->dir ? COLOR_PAIR(PAIR_CURRENT) | A_BOLD
                                 : COLOR_PAIR(PAIR_CROSS) | A_BOLD;
        else if (clue_filled(p, c))
            attr = COLOR_PAIR(PAIR_DONE);
        for (int k = 0; k < n; k++, at++) {
            if (at < 0 || at >= h)
                continue;
            attrset(attr);
            fill(y + at, x, w);
            if (k == 0)
                mvprintw(y + at, x, "%3d", c->number);
            put_text(y + at, x + INDENT, c->text + lines[k].start, lines[k].len, text_w);
        }
    }
}

static void draw_header(const Game *g)
{
    const Puzzle *p = g->p;
    attrset(COLOR_PAIR(PAIR_TITLE) | A_BOLD);
    fill(0, 0, COLS);
    char right[64];
    snprintf(right, sizeof right, "%s%ld:%02ld:%02ld", g->dirty ? "* " : "", p->elapsed / 3600,
             p->elapsed / 60 % 60, p->elapsed % 60);
    int rw = (int)strlen(right);
    char *title = xasprintf("%s%s%s", *p->title ? p->title : "Untitled",
                            *p->author ? " - " : "", p->author);
    put_text(0, 1, title, strlen(title), COLS - rw - 4);
    free(title);
    mvaddstr(0, COLS - rw - 1, right);

    const Clue *c = current_clue(g);
    if (!c)
        return;
    attrset(COLOR_PAIR(PAIR_CLUE) | A_BOLD);
    char *text = xasprintf("%d %s: %s (%d)", c->number, dir_name(c->dir), c->text, c->len);
    Span lines[2];
    size_t n = text_wrap(text, COLS - 2, lines, 2);
    for (size_t i = 0; i < n; i++)
        put_text(1 + (int)i, 1, text + lines[i].start, lines[i].len, COLS - 2);
    free(text);
}

static void draw_popup(const char *title, const char *text, int width)
{
    static Span lines[MAX_LINES];
    if (width > COLS - 6)
        width = COLS - 6;
    int n = (int)text_wrap(text, width, lines, MAX_LINES);
    int shown = n > LINES - 4 ? LINES - 4 : n;
    int w = width + 4, h = shown + 2, y = (LINES - h) / 2, x = (COLS - w) / 2;
    attrset(COLOR_PAIR(PAIR_POPUP));
    for (int i = 0; i < h; i++)
        fill(y + i, x, w);
    for (int i = 1; i < w - 1; i++) {
        mvaddstr(y, x + i, "─");
        mvaddstr(y + h - 1, x + i, "─");
    }
    for (int i = 1; i < h - 1; i++) {
        mvaddstr(y + i, x, "│");
        mvaddstr(y + i, x + w - 1, "│");
    }
    mvaddstr(y, x, "┌");
    mvaddstr(y, x + w - 1, "┐");
    mvaddstr(y + h - 1, x, "└");
    mvaddstr(y + h - 1, x + w - 1, "┘");
    attron(A_BOLD);
    mvprintw(y, x + 2, " %s ", title);
    attroff(A_BOLD);
    for (int i = 0; i < shown; i++)
        put_text(y + 1 + i, x + 2, text + lines[i].start, lines[i].len, width);
    static const char hint[] = " any key closes ";
    if (w > (int)sizeof hint + 4)
        mvaddstr(y + h - 1, x + w - (int)sizeof hint - 1, hint);
}

static const char help_text[] =
    "Arrows           move between cells\n"
    "Tab              switch across / down\n"
    "A-Z, 0-9         fill the cell and advance\n"
    "Space / Delete   clear the cell\n"
    "Backspace        clear, stepping back\n"
    "Enter            next clue\n"
    "Shift-Tab        previous clue\n"
    "Home / End       start / end of the word\n"
    "\n"
    "F1 or ?          this help\n"
    "F2               mark wrong letters\n"
    "F3 / F4          reveal letter / word\n"
    "F5 / F6          save / load progress\n"
    "F7               author and description\n"
    "Esc Esc          quit\n"
    "\n"
    "Red letters are wrong, green were revealed.";

static void draw(const Game *g)
{
    erase();
    if (LINES < 10 || COLS < 30) {
        attrset(A_NORMAL);
        put_text(0, 0, "Window too small", 16, COLS);
        /* Prompts still matter here: Esc works at any size. */
        put_text(1, 0, g->message, strlen(g->message), COLS);
        refresh();
        return;
    }
    const Puzzle *p = g->p;
    draw_header(g);

    View v = make_view(g);
    (v.boxed ? draw_boxed : draw_compact)(g, &v, GRID_TOP, 1);

    int x = 1 + v.width + 2, w = COLS - x - 1, h = LINES - GRID_TOP - FOOTER;
    if (w >= 2 * MIN_LIST + 8) {
        int col = (w - 2) / 2;
        if (col > 48)
            col = 48;
        draw_clue_list(g, DIR_ACROSS, GRID_TOP, x, h, col);
        draw_clue_list(g, DIR_DOWN, GRID_TOP, x + col + 2, h, col);
    } else if (w >= MIN_LIST) {
        draw_clue_list(g, DIR_ACROSS, GRID_TOP, x, h / 2, w);
        draw_clue_list(g, DIR_DOWN, GRID_TOP + h / 2, x, h - h / 2, w);
    }

    attrset(COLOR_PAIR(g->message_pair) | A_BOLD);
    put_text(LINES - 2, 1, g->message, strlen(g->message), COLS - 2);
    static const char keys[] =
        "F1 Help  Tab Dir  F2 Check  F3/F4 Reveal  F5 Save  F6 Load  F7 Info  Esc Quit";
    static const char short_keys[] = "F1 Help  Tab Dir  Esc Quit";
    const char *hint = COLS >= (int)sizeof keys + 1 ? keys : short_keys;
    attrset(COLOR_PAIR(PAIR_KEYS));
    fill(LINES - 1, 0, COLS);
    put_text(LINES - 1, 1, hint, strlen(hint), COLS - 2);

    if (g->popup == POPUP_HELP) {
        draw_popup("Help", help_text, 46);
    } else if (g->popup == POPUP_INFO) {
        char *text = xasprintf("Title:  %s\nAuthor: %s%s%s\n\n%s",
                               *p->title ? p->title : "Untitled",
                               *p->author ? p->author : "Unknown",
                               *p->copyright ? "\n" : "", p->copyright,
                               *p->notes ? p->notes : "This puzzle has no description.");
        draw_popup("Puzzle info", text, 64);
        free(text);
    } else if (g->popup == POPUP_SOLVED) {
        int revealed = 0;
        for (int i = 0; i < p->width * p->height; i++)
            revealed += (p->marks[i] & MARK_REVEALED) != 0;
        char *text = xasprintf("Congratulations, you solved it!\n\nTime: %ld:%02ld:%02ld\n"
                               "Letters revealed: %d",
                               p->elapsed / 3600, p->elapsed / 60 % 60, p->elapsed % 60, revealed);
        draw_popup("Solved", text, 36);
        free(text);
    }
    refresh();
}

/* ---- input -------------------------------------------------------------- */

/* A lone Esc is a key press; Esc with more bytes right behind it is a terminal
 * sequence ncurses does not know (or Alt+key), which must not reach the grid. */
static bool swallow_sequence(void)
{
    nodelay(stdscr, true);
    int ch = getch();
    bool sequence = ch != ERR && ch != KEY_ESCAPE;
    if (ch == KEY_ESCAPE)
        ungetch(ch);
    else
        while (ch != ERR)
            ch = getch();
    timeout(TICK_MS);
    return sequence;
}

static void handle_key(Game *g, int key)
{
    if (key == KEY_RESIZE) {
        /* Terminals reflow their contents, so repaint from scratch. */
        clearok(stdscr, true);
        return;
    }
    if (key == KEY_ESCAPE && swallow_sequence())
        return;
    if (g->popup != POPUP_NONE) {
        g->popup = POPUP_NONE;
        return;
    }
    Confirm confirmed = g->confirm;
    g->confirm = CONFIRM_NONE;
    g->message[0] = '\0';

    switch (key) {
    case KEY_ESCAPE:
        if (confirmed == CONFIRM_QUIT) {
            g->quit = true;
            return;
        }
        g->confirm = CONFIRM_QUIT;
        say(g, PAIR_WARN, g->dirty
            ? "Unsaved progress! Press Esc again to quit, F5 to save, any other key to go on."
            : "Press Esc again to quit, any other key to go on.");
        return;
    case KEY_UP:    move_cursor(g, -1, 0); break;
    case KEY_DOWN:  move_cursor(g, 1, 0); break;
    case KEY_LEFT:  move_cursor(g, 0, -1); break;
    case KEY_RIGHT: move_cursor(g, 0, 1); break;
    case '\t':
        if (clue_index(g, !g->dir) >= 0)
            g->dir = !g->dir;
        else
            say(g, PAIR_INFO, "No %s word here.", g->dir == DIR_ACROSS ? "down" : "across");
        break;
    case '\r': case '\n': case KEY_ENTER: cycle_clue(g, 1); break;
    case KEY_BTAB:  cycle_clue(g, -1); break;
    case KEY_HOME:  step_in_word(g, current_clue(g) ? -word_offset(g, current_clue(g)) : 0); break;
    case KEY_END:
        if (current_clue(g))
            step_in_word(g, current_clue(g)->len - 1 - word_offset(g, current_clue(g)));
        break;
    case ' ':
        set_cell(g, CELL_EMPTY);
        step_in_word(g, 1);
        break;
    case KEY_DC:    set_cell(g, CELL_EMPTY); break;
    case KEY_BACKSPACE: case 127: case '\b': backspace(g); break;
    case '?': case KEY_F(1): g->popup = POPUP_HELP; break;
    case KEY_F(2):  check_grid(g); break;
    case KEY_F(3):  reveal(g, false); break;
    case KEY_F(4):  reveal(g, true); break;
    case KEY_F(5):  save_progress(g); break;
    case KEY_F(6):  load_progress(g, confirmed); break;
    case KEY_F(7):  g->popup = POPUP_INFO; break;
    default:
        if (key >= 'a' && key <= 'z')
            key -= 'a' - 'A';
        if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9'))
            type_letter(g, (char)key);
    }
}

static void tick(Game *g)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    if (!g->solved)
        g->p->elapsed += ts.tv_sec - g->last_tick;
    g->last_tick = ts.tv_sec;
}

char *ui_play(Puzzle *p, bool unsaved, const char *notice)
{
    Game g = {.p = p, .dirty = unsaved, .solved = puzzle_solved(p)};
    go_to_start(&g);
    char *path = save_path(p);
    if (notice)
        say(&g, PAIR_INFO, "%s", notice);
    else if (!unsaved && puz_probe(path))
        say(&g, PAIR_INFO, "Saved progress found: press F6 to load it.");
    else
        say(&g, PAIR_INFO, "Press F1 for help.");
    free(path);

    set_escdelay(25);
    initscr();
    init_colors();
    cbreak();
    noecho();
    nonl();
    curs_set(0);
    keypad(stdscr, true);
    timeout(TICK_MS);
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    g.last_tick = ts.tv_sec;
    int failures = 0;
    while (!g.quit) {
        tick(&g);
        draw(&g);
        struct timespec before, after;
        clock_gettime(CLOCK_MONOTONIC, &before);
        int key = getch();
        if (key != ERR) {
            failures = 0;
            tick(&g);
            handle_key(&g, key);
            continue;
        }
        /* getch failing without waiting means the terminal has gone away. */
        clock_gettime(CLOCK_MONOTONIC, &after);
        long ms = (after.tv_sec - before.tv_sec) * 1000 + (after.tv_nsec - before.tv_nsec) / 1000000;
        failures = ms < TICK_MS / 5 ? failures + 1 : 0;
        if (failures > 20)
            break;
    }
    endwin();
    puzzle_free(g.p);
    return g.saved_path;
}
