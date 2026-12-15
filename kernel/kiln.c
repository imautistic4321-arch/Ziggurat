// kiln.c - Kiln, an interactive course in Clay.
//
// The lessons live in /Docs/Kiln.txt. Each one explains a piece of the
// language with examples, then gives you a task: you write the code in the
// built-in editor, press F5, and Kiln compiles it, runs it in a sandbox task
// whose printing is captured, and checks the result (the exact output, words
// it must contain, functions it must use, or pixels it must have drawn).
// Quizzes ask a question with a few answers. Hints, the solution, XP, levels
// and a daily streak are there too; progress is kept in /Home/kiln.sav.
//
// "kiln test" runs every lesson's solution (and starter) through the same
// checker and reports to the serial log, so the course is verified as a whole.
#include "kernel.h"

#define KW 624
#define KH 440
#define HDR 14
#define LW 296                    // lesson text panel
#define RX (LW + 4)               // right panel: editor and output
#define RW (KW - RX)
#define ED_Y (HDR + 2)
#define ED_H 244
#define BTN_Y (ED_Y + ED_H + 3)
#define OUT_Y (BTN_Y + 15)
#define FOOT_Y (KH - 10)
#define LINE_H 10
#define LCOLS ((LW - 14) / 8)
#define GUT 2
#define ED_ROWS ((ED_H - 4) / 8)
#define ED_COLS ((RW - GUT * 8 - 8) / 8)
#define TEXT_Y (HDR + 26)         // first line of the scrolling lesson text
#define TEXT_ROWS ((FOOT_Y - TEXT_Y - 2) / LINE_H)
#define MAXL 128
#define MAXU 24
#define CODE_MAX 6000
#define CAP_SIZE 16384
#define MAXD 900

enum { M_RUN, M_DRAW, M_FREE, M_QUIZ };
enum { R_NONE, R_OK, R_FAIL, R_INFO, R_RUNNING };
enum { DK_TEXT, DK_CODE, DK_HEAD, DK_BULLET, DK_INDENT };

typedef struct { int x, y, color; } Pix;

typedef struct {
    char title[48];
    int unit, xp, mode;
    char *body, *task, *start, *solution, *expect, *input, *why;
    char *contains[6]; int ncontains;
    char *need[8]; int nneed;
    Pix pix[6]; int npix;
    char *hint[4]; int nhint;
    char *choice[5]; int nchoice, answer;
    u8 done;                      // 0 not yet, 1 solved, 2 solved after seeing the solution
    char *draft;                  // what you typed, kept while Kiln is open
} Lesson;

typedef struct { char name[40]; int first, count; } Unit;

typedef struct { const char *s; short n; u8 kind; u8 code_in; u8 color; } DLine;

typedef struct { char *s; int n, cap; } Sb;

typedef struct {
    char *s;
    int len, cur, top, left;
    int err_line;                 // 1-based line of the last compile error, 0 none
} Ed;

// one run of the code in the editor: a task with a capture terminal
typedef struct {
    volatile int state;           // 0 running, 1 finished, 2 compile error, 3 crashed
    int task_id;
    char msg[300];
    bool has_win;
    u64 started;
} Run;

static Run run;
static Term *capt;
static char run_src[CODE_MAX + 64];
static volatile int run_gen;

// ------------------------------------------------------------------ state

static Lesson *L;
static int nl;
static Unit U[MAXU];
static int nu;
static Window *win;
static bool test_mode;
static int screen;                // 0 map, 1 lesson
static int cur;                   // open lesson
static int map_unit, map_sel;
static int xp, streak, best_streak, last_day, last_lesson = -1;
static Ed ed;
static DLine dl[MAXD];
static int ndl, lscroll;
static char *dtext;
static int dtext_n, dtext_cap;
static int hints_shown;
static bool sol_armed, used_solution;
static int result_kind;
static char result[600];
static bool running;
static int placed_w, placed_h;   // size of the program window when Kiln last placed it
static int quiz_wrong, quiz_tries;
static bool quiz_done;
static int btn_x[6], btn_w[6], nbtn;
static int col_ok_bg, col_err_bg, col_clay, col_errline, col_code_bg, col_paper;
static bool redraw = true;
static int last_blink = -1;
static u64 last_key_tick;
// self-test
static int t_index = -1, t_phase, t_pass, t_fail, t_warn;
static bool t_last_ok;
static char t_fails[1200];

static const char *level_names[] = {
    "Wet Clay", "Pinched", "Coiled", "Wedged", "Thrown", "Trimmed", "Leather Hard",
    "Bisque", "Glazed", "Fired", "Kiln Master",
};
static const char *praise[] = {
    "CORRECT!", "NICELY DONE!", "THAT'S IT!", "PERFECT!", "GREAT WORK!", "WELL SHAPED!",
};
static const char *color_names[16] = {
    "BLACK", "BLUE", "GREEN", "CYAN", "RED", "PURPLE", "ORANGE", "LTGRAY",
    "DKGRAY", "LTBLUE", "LTGREEN", "LTCYAN", "LTRED", "PINK", "YELLOW", "WHITE",
};

static int total_done(void) { int n = 0; for (int i = 0; i < nl; i++) if (L[i].done) n++; return n; }
static int level_of(int x) { return MIN(x / 100, COUNT(level_names) - 1); }
static int today(void) { return (int)(fs_now() / 86400); }

// ------------------------------------------------------------------ text helpers

static void sb_add(Sb *b, const char *s, int n) {
    if (b->n + n + 1 > b->cap) {
        int nc = MAX(b->cap * 2, b->n + n + 64);
        char *ns = kmalloc(nc);
        if (b->s) memcpy(ns, b->s, b->n);
        kfree(b->s);
        b->s = ns;
        b->cap = nc;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}

static char *sb_take(Sb *b) {
    while (b->n && b->s[b->n - 1] == '\n') b->s[--b->n] = 0;
    char *r = b->s ? b->s : kstrdup("");
    b->s = NULL;
    b->n = b->cap = 0;
    return r;
}

static int color_by_name(const char *s) {
    for (int i = 0; i < 16; i++) if (!strcasecmp(s, color_names[i])) return i;
    if (!strncasecmp(s, "rgb:", 4)) {
        const char *q = s + 4;
        int r = (int)strtoll(q, &q, 10); if (*q == ',') q++;
        int g = (int)strtoll(q, &q, 10); if (*q == ',') q++;
        int b = (int)strtoll(q, &q, 10);
        return gfx_rgb(r, g, b);
    }
    return (int)strtoll(s, NULL, 0);
}

static void color_str(int c, char *out, int cap) {
    if (c >= 0 && c < 16) strlcpy(out, color_names[c], cap);
    else snprintf(out, cap, "color %d", c);
}

// ------------------------------------------------------------------ the course file

enum { B_NONE, B_CODE, B_START, B_SOL, B_EXPECT, B_INPUT, B_CHOICE };

static void finish_lesson(Lesson *c, Sb *body, Sb *task) {
    if (!c) return;
    c->body = sb_take(body);
    c->task = sb_take(task);
    if (!c->xp) c->xp = c->mode == M_QUIZ ? 5 : 10;
    if (!c->start) c->start = kstrdup("");
}

static void parse(const char *src, u32 len) {
    Sb body = { 0 }, task = { 0 }, blk = { 0 };
    int target = 0, block = B_NONE;
    Lesson *c = NULL;
    const char *p = src, *end = src + len;
    nl = nu = 0;
    while (p < end) {
        const char *e = p;
        while (e < end && *e != '\n') e++;
        int n = (int)(e - p);
        if (n && p[n - 1] == '\r') n--;
        char line[256];
        int ln = MIN(n, 255);
        memcpy(line, p, ln);
        line[ln] = 0;
        p = e + 1;
        if (block) {
            if (!strcmp(line, "@end")) {
                if (block == B_START) c->start = sb_take(&blk);
                else if (block == B_SOL) c->solution = sb_take(&blk);
                else if (block == B_EXPECT) c->expect = sb_take(&blk);
                else if (block == B_INPUT) c->input = sb_take(&blk);
                block = B_NONE;
                continue;
            }
            if (block == B_CODE) {
                Sb *t = target ? &task : &body;
                sb_add(t, "\x01", 1);
                sb_add(t, line, ln);
                sb_add(t, "\n", 1);
            } else if (block == B_CHOICE) {
                if (ln && c->nchoice < 5) {
                    const char *q = line;
                    if (*q == '*') { c->answer = c->nchoice; q++; }
                    while (*q == ' ') q++;
                    c->choice[c->nchoice++] = kstrdup(q);
                }
            } else {
                sb_add(&blk, line, ln);
                sb_add(&blk, "\n", 1);
            }
            continue;
        }
        if (line[0] == '#' && line[1] == '#') continue;           // a note in the course file
        if (line[0] == '@') {
            char *word = line + 1, *arg = word;
            while (*arg && *arg != ' ') arg++;
            if (*arg) *arg++ = 0;
            while (*arg == ' ') arg++;
            if (!strcmp(word, "unit")) {
                finish_lesson(c, &body, &task);
                c = NULL;
                if (nu < MAXU) {
                    strlcpy(U[nu].name, arg, sizeof U[nu].name);
                    U[nu].first = nl;
                    U[nu].count = 0;
                    nu++;
                }
                continue;
            }
            if (!strcmp(word, "lesson")) {
                finish_lesson(c, &body, &task);
                c = NULL;
                if (nl >= MAXL || !nu) continue;
                c = &L[nl++];
                memset(c, 0, sizeof *c);
                strlcpy(c->title, arg, sizeof c->title);
                c->unit = nu - 1;
                U[nu - 1].count++;
                target = 0;
                continue;
            }
            if (!c) continue;
            if (!strcmp(word, "xp")) c->xp = (int)strtoll(arg, NULL, 10);
            else if (!strcmp(word, "mode")) {
                c->mode = !strcmp(arg, "draw") ? M_DRAW : !strcmp(arg, "free") ? M_FREE : !strcmp(arg, "quiz") ? M_QUIZ : M_RUN;
            } else if (!strcmp(word, "task") || !strcmp(word, "question")) target = 1;
            else if (!strcmp(word, "code")) block = B_CODE;
            else if (!strcmp(word, "start")) block = B_START;
            else if (!strcmp(word, "solution")) block = B_SOL;
            else if (!strcmp(word, "expect")) block = B_EXPECT;
            else if (!strcmp(word, "input")) block = B_INPUT;
            else if (!strcmp(word, "choice")) block = B_CHOICE;
            else if (!strcmp(word, "contains") && c->ncontains < 6) c->contains[c->ncontains++] = kstrdup(arg);
            else if (!strcmp(word, "need") && c->nneed < 8) c->need[c->nneed++] = kstrdup(arg);
            else if (!strcmp(word, "hint") && c->nhint < 4) c->hint[c->nhint++] = kstrdup(arg);
            else if (!strcmp(word, "why")) c->why = kstrdup(arg);
            else if (!strcmp(word, "pixel") && c->npix < 6) {
                const char *q = arg;
                Pix *px = &c->pix[c->npix++];
                px->x = (int)strtoll(q, &q, 10);
                px->y = (int)strtoll(q, &q, 10);
                while (*q == ' ') q++;
                px->color = color_by_name(q);
            } else klog("kiln: unknown @%s in lesson %s", word, c->title);
            continue;
        }
        if (!c) continue;
        Sb *t = target ? &task : &body;
        sb_add(t, line, ln);
        sb_add(t, "\n", 1);
    }
    finish_lesson(c, &body, &task);
    kfree(blk.s);
}

// ------------------------------------------------------------------ progress

static void save(void) {
    if (test_mode) return;
    Sb b = { 0 };
    char line[96];
    int n = snprintf(line, sizeof line, "KILN 1\nxp %d\nstreak %d\nbest %d\nday %d\nlast %d\n",
                     xp, streak, best_streak, last_day, last_lesson);
    sb_add(&b, line, n);
    for (int i = 0; i < nl; i++) {
        if (!L[i].done) continue;
        n = snprintf(line, sizeof line, "done %d %s\n", L[i].done, L[i].title);
        sb_add(&b, line, n);
    }
    fs_write("/", "/Home/kiln.sav", b.s, (u32)b.n);
    kfree(b.s);
}

static void load(void) {
    xp = streak = best_streak = last_day = 0;
    last_lesson = -1;
    FsNode *f = fs_lookup("/", "/Home/kiln.sav");
    if (!f || f->dir) return;
    const char *p = (const char *)f->data, *end = p + f->size;
    while (p < end) {
        const char *e = p;
        while (e < end && *e != '\n') e++;
        char line[96];
        int n = MIN((int)(e - p), 95);
        memcpy(line, p, n);
        line[n] = 0;
        p = e + 1;
        const char *v = strchr(line, ' ');
        if (!v) continue;
        v++;
        if (!strncmp(line, "xp ", 3)) xp = (int)strtoll(v, NULL, 10);
        else if (!strncmp(line, "streak ", 7)) streak = (int)strtoll(v, NULL, 10);
        else if (!strncmp(line, "best ", 5)) best_streak = (int)strtoll(v, NULL, 10);
        else if (!strncmp(line, "day ", 4)) last_day = (int)strtoll(v, NULL, 10);
        else if (!strncmp(line, "last ", 5)) last_lesson = (int)strtoll(v, NULL, 10);
        else if (!strncmp(line, "done ", 5)) {
            const char *q = v;
            int d = (int)strtoll(q, &q, 10);
            while (*q == ' ') q++;
            for (int i = 0; i < nl; i++)
                if (!strcmp(L[i].title, q)) { L[i].done = (u8)CLAMP(d, 1, 2); break; }
        }
    }
    if (today() > last_day + 1) streak = 0;     // a day was missed
    if (last_lesson >= nl) last_lesson = -1;
}

static void bump_streak(void) {
    int d = today();
    if (d == last_day) return;
    streak = d == last_day + 1 ? streak + 1 : 1;
    if (streak > best_streak) best_streak = streak;
    last_day = d;
}

// ------------------------------------------------------------------ lesson text layout

static char *dt_add(const char *s, int n) {
    if (dtext_n + n + 1 > dtext_cap) return NULL;
    char *r = dtext + dtext_n;
    memcpy(r, s, n);
    dtext_n += n;
    dtext[dtext_n] = 0;
    return r;
}

static void emit(const char *s, int n, int kind, bool code_in, int color) {
    if (ndl >= MAXD) return;
    DLine *d = &dl[ndl++];
    d->s = s;
    d->n = (short)n;
    d->kind = (u8)kind;
    d->code_in = code_in;
    d->color = (u8)color;
}

// word-wraps one paragraph; text between `backticks` is code and the backticks take no room
static void wrap_para(const char *s, int n, int cols, int kind, int kind_cont, int color) {
    int i = 0;
    bool code = false;
    while (i < n) {
        while (i < n && s[i] == ' ') i++;
        if (i >= n) break;
        int start = i, vis = 0, j = i, last_break = -1;
        bool cs = code, lb_code = code;
        while (j < n) {
            if (s[j] == '`') { cs = !cs; j++; continue; }
            if (s[j] == ' ') { last_break = j; lb_code = cs; }
            if (vis >= cols) break;
            vis++;
            j++;
        }
        int stop;
        bool after;
        if (j >= n) { stop = n; after = cs; }
        else if (last_break > start) { stop = last_break; after = lb_code; }
        else { stop = j; after = cs; }
        emit(s + start, stop - start, kind, code, color);
        code = after;
        i = stop;
        kind = kind_cont;
    }
}

// lays out a block of lesson text: paragraphs, "- " bullets and code lines
static void lay_text(const char *s, int color) {
    const char *p = s;
    while (*p) {
        const char *e = p;
        while (*e && *e != '\n') e++;
        int n = (int)(e - p);
        if (*p == '\x01') {
            emit(p + 1, n - 1, DK_CODE, false, 0);
            p = *e ? e + 1 : e;
            continue;
        }
        if (n == 0) {
            emit("", 0, DK_TEXT, false, color);
            p = *e ? e + 1 : e;
            continue;
        }
        // a paragraph: this line and the plain lines after it, joined with spaces
        bool bullet = n >= 2 && p[0] == '-' && p[1] == ' ';
        char *start = dtext + dtext_n;
        int len = 0;
        const char *q = p;
        for (;;) {
            const char *qe = q;
            while (*qe && *qe != '\n') qe++;
            int qn = (int)(qe - q);
            if (len) { if (!dt_add(" ", 1)) break; len++; }
            if (!dt_add(q, qn)) break;
            len += qn;
            q = *qe ? qe + 1 : qe;
            if (!*q || *q == '\n' || *q == '\x01' || (q[0] == '-' && q[1] == ' ')) break;
        }
        if (bullet) wrap_para(start + 2, len - 2, LCOLS - 2, DK_BULLET, DK_INDENT, color);
        else wrap_para(start, len, LCOLS, DK_TEXT, DK_TEXT, color);
        p = q;
    }
}

static void layout(void) {
    Lesson *ls = &L[cur];
    ndl = 0;
    kfree(dtext);
    dtext_cap = (int)strlen(ls->body) + (int)strlen(ls->task) + 2048;
    dtext = kmalloc(dtext_cap);
    dtext_n = 0;
    lay_text(ls->body, C_BLUE);
    emit("", 0, DK_TEXT, false, C_BLUE);
    emit(ls->mode == M_QUIZ ? "QUESTION" : "YOUR TASK", ls->mode == M_QUIZ ? 8 : 9, DK_HEAD, false, C_RED);
    lay_text(ls->task, C_BLACK);
    for (int i = 0; i < hints_shown && i < ls->nhint; i++) {
        emit("", 0, DK_TEXT, false, C_BLUE);
        char *h = dt_add("HINT 1", 6);
        if (h) h[5] = (char)('1' + i);
        emit(h ? h : "HINT", h ? 6 : 4, DK_HEAD, false, C_PURPLE);
        lay_text(ls->hint[i], C_PURPLE);
    }
    if (ls->mode == M_QUIZ && quiz_done && ls->why) {
        emit("", 0, DK_TEXT, false, C_BLUE);
        emit("WHY", 3, DK_HEAD, false, C_GREEN);
        lay_text(ls->why, C_GREEN);
    }
    lscroll = CLAMP(lscroll, 0, MAX(0, ndl - TEXT_ROWS));
}

// ------------------------------------------------------------------ syntax colors

enum { HL_TEXT, HL_KEY, HL_TYPE, HL_FUNC, HL_CONST, HL_NUM, HL_STR, HL_COMMENT, HL_PRE };
static const u8 hl_color[] = { C_BLUE, C_PURPLE, C_CYAN, C_RED, C_RED, C_ORANGE, C_GREEN, C_DKGRAY, C_PINK };

static bool highlight(const char *s, int n, bool in_comment, u8 *out) {
    int i = 0;
    bool pre = false;
    for (int k = 0; k < n && (s[k] == ' ' || s[k] == '#'); k++) if (s[k] == '#') { pre = true; break; }
    while (i < n) {
        if (in_comment) {
            out[i] = HL_COMMENT;
            if (s[i] == '*' && i + 1 < n && s[i + 1] == '/') { out[i + 1] = HL_COMMENT; i += 2; in_comment = false; continue; }
            i++;
            continue;
        }
        char c = s[i];
        if (c == '/' && i + 1 < n && s[i + 1] == '/') { while (i < n) out[i++] = HL_COMMENT; break; }
        if (c == '/' && i + 1 < n && s[i + 1] == '*') { out[i++] = HL_COMMENT; out[i++] = HL_COMMENT; in_comment = true; continue; }
        if (c == '"' || c == '\'') {
            out[i++] = HL_STR;
            while (i < n && s[i] != c) {
                if (s[i] == '\\' && i + 1 < n) out[i++] = HL_STR;
                out[i++] = HL_STR;
            }
            if (i < n) out[i++] = HL_STR;
            continue;
        }
        if (isdigit(c) || (c == '.' && i + 1 < n && isdigit(s[i + 1]))) {
            while (i < n && (isalnum(s[i]) || s[i] == '.')) out[i++] = HL_NUM;
            continue;
        }
        if (isalpha(c) || c == '_') {
            int st = i;
            while (i < n && (isalnum(s[i]) || s[i] == '_')) i++;
            int k = clay_builtin_kind(s + st, i - st);
            u8 h = k == 1 ? HL_KEY : k == 2 ? HL_TYPE : k == 3 ? HL_FUNC : k == 4 ? HL_CONST : HL_TEXT;
            if (pre && st > 0 && s[st - 1] == '#') h = HL_PRE;
            for (int j = st; j < i; j++) out[j] = h;
            continue;
        }
        out[i++] = (pre && c == '#') ? HL_PRE : HL_TEXT;
    }
    return in_comment;
}

static void draw_code_line(Canvas *c, int x, int y, const char *s, int n, int from, int cols, bool *inc) {
    static u8 hl[512];
    n = MIN(n, (int)sizeof hl);
    *inc = highlight(s, n, *inc, hl);
    for (int i = from; i < n && i - from < cols; i++)
        if (s[i] != ' ') g_char(c, x + (i - from) * 8, y, (u8)s[i], hl_color[hl[i]], -1);
}

// ------------------------------------------------------------------ editor

static int ln_start(int pos) { while (pos > 0 && ed.s[pos - 1] != '\n') pos--; return pos; }
static int ln_end(int pos) { while (pos < ed.len && ed.s[pos] != '\n') pos++; return pos; }
static int line_of(int pos) { int l = 0; for (int i = 0; i < pos; i++) if (ed.s[i] == '\n') l++; return l; }
static int nlines(void) { return line_of(ed.len) + 1; }
static int pos_of_line(int line) {
    int p = 0;
    while (line > 0 && p < ed.len) if (ed.s[p++] == '\n') line--;
    return p;
}

static void ed_set(const char *text) {
    ed.len = MIN((int)strlen(text), CODE_MAX);
    memcpy(ed.s, text, ed.len);
    if (ed.len && ed.s[ed.len - 1] != '\n' && ed.len < CODE_MAX) ed.s[ed.len++] = '\n';   // start on a fresh line
    ed.s[ed.len] = 0;
    ed.cur = ed.len;
    ed.top = ed.left = 0;
    ed.err_line = 0;
}

static void ed_scroll(void) {
    int l = line_of(ed.cur), col = ed.cur - ln_start(ed.cur);
    if (l < ed.top) ed.top = l;
    if (l >= ed.top + ED_ROWS) ed.top = l - ED_ROWS + 1;
    if (col < ed.left) ed.left = col;
    if (col >= ed.left + ED_COLS) ed.left = col - ED_COLS + 1;
}

static void ed_insert(const char *t, int n) {
    if (ed.len + n > CODE_MAX) return;
    memmove(ed.s + ed.cur + n, ed.s + ed.cur, ed.len - ed.cur);
    memcpy(ed.s + ed.cur, t, n);
    ed.len += n;
    ed.cur += n;
    ed.s[ed.len] = 0;
}

static void ed_delete(int at, int n) {
    if (at < 0 || at + n > ed.len || n <= 0) return;
    memmove(ed.s + at, ed.s + at + n, ed.len - at - n);
    ed.len -= n;
    ed.s[ed.len] = 0;
    if (ed.cur > at) ed.cur = MAX(at, ed.cur - n);
}

static bool only_spaces(int from, int to) {
    for (int i = from; i < to; i++) if (ed.s[i] != ' ') return false;
    return true;
}

static void ed_vert(int dl_) {
    int col = ed.cur - ln_start(ed.cur);
    int l = CLAMP(line_of(ed.cur) + dl_, 0, nlines() - 1);
    int s = pos_of_line(l);
    ed.cur = MIN(s + col, ln_end(s));
}

static void ed_key(int k, int mods) {
    bool ctrl = mods & MOD_CTRL;
    int ls = ln_start(ed.cur);
    switch (k) {
    case KEY_LEFT: if (ed.cur > 0) ed.cur--; break;
    case KEY_RIGHT: if (ed.cur < ed.len) ed.cur++; break;
    case KEY_UP: ed_vert(-1); break;
    case KEY_DOWN: ed_vert(1); break;
    case KEY_PGUP: ed_vert(-(ED_ROWS - 1)); break;
    case KEY_PGDN: ed_vert(ED_ROWS - 1); break;
    case KEY_HOME:
        if (ctrl) { ed.cur = 0; break; }
        {
            int fs = ls;
            while (fs < ed.len && ed.s[fs] == ' ') fs++;
            ed.cur = ed.cur == fs ? ls : fs;
        }
        break;
    case KEY_END: ed.cur = ctrl ? ed.len : ln_end(ed.cur); break;
    case KEY_BKSP:
        if (ed.cur == 0) break;
        if (ed.cur - ls >= 4 && (ed.cur - ls) % 4 == 0 && only_spaces(ls, ed.cur)) ed_delete(ed.cur - 4, 4);
        else ed_delete(ed.cur - 1, 1);
        break;
    case KEY_DEL: ed_delete(ed.cur, 1); break;
    case KEY_ENTER: {
        int ind = 0;
        while (ls + ind < ed.len && ed.s[ls + ind] == ' ') ind++;
        int b = ed.cur - 1;
        while (b >= ls && ed.s[b] == ' ') b--;
        bool open = b >= ls && ed.s[b] == '{';
        bool close_next = ed.cur < ed.len && ed.s[ed.cur] == '}';
        char buf[96];
        int n = 0, extra = open ? 4 : 0;
        buf[n++] = '\n';
        for (int i = 0; i < ind + extra && n < 80; i++) buf[n++] = ' ';
        ed_insert(buf, n);
        if (open && close_next) {
            int keep = ed.cur;
            n = 0;
            buf[n++] = '\n';
            for (int i = 0; i < ind && n < 80; i++) buf[n++] = ' ';
            ed_insert(buf, n);
            ed.cur = keep;
        }
        break;
    }
    case KEY_TAB: {
        int col = ed.cur - ls;
        char sp[4] = { ' ', ' ', ' ', ' ' };
        ed_insert(sp, 4 - col % 4);
        break;
    }
    default:
        if (ctrl) break;
        if (k == '}' && ed.cur - ls >= 4 && only_spaces(ls, ed.cur)) ed_delete(ed.cur - 4, 4);
        if (k >= 32 && k < 256) { char ch = (char)k; ed_insert(&ch, 1); }
        break;
    }
    ed.err_line = 0;
    ed_scroll();
}

static void ed_click(int x, int y) {
    int row = (y - ED_Y - 2) / 8, col = (x - RX - GUT * 8 - 4) / 8;
    if (row < 0 || col < -GUT) return;
    int l = CLAMP(ed.top + row, 0, nlines() - 1);
    int s = pos_of_line(l);
    ed.cur = MIN(s + MAX(0, ed.left + col), ln_end(s));
}

// ------------------------------------------------------------------ running and checking

static void runner(void *arg) {
    int gen = (int)(i64)arg;
    Task *t = g_cur;
    if (t->kill || gen != run_gen) task_exit();
    t->term = capt;
    t->own_term = false;
    strlcpy(t->cwd, "/Home/Kiln", sizeof t->cwd);
    t->clay = clay_new();
    char *src = kstrdup(run_src);
    char err[300];
    u64 catcher[10];
    if (k_setjmp(catcher)) {
        if (gen == run_gen) {
            strlcpy(run.msg, t->fault, sizeof run.msg);
            run.state = 3;
        }
        task_exit();
    }
    t->catch_buf = catcher;
    bool ok = clay_run(t->clay, src, "code", false, err, sizeof err);
    t->catch_buf = NULL;
    if (gen != run_gen) task_exit();
    if (!ok) {
        strlcpy(run.msg, err, sizeof run.msg);
        run.state = 2;
        return;
    }
    Window *w = t->gwin;
    run.has_win = w != NULL;
    if (w) win_flip(w);
    run.state = 1;
    if (!w) return;
    // a finished picture stays up until it is closed, Esc, or the next run
    for (;;) {
        Event e;
        while (win_poll(w, &e)) {
            if (e.type == EV_CLOSE) return;
            if (e.type == EV_KEY && (e.key == KEY_ESC || e.key == KEY_ENTER)) return;
        }
        task_sleep(100);
    }
}

static void stop_run(void) {
    run_gen++;
    if (run.task_id && task_get(run.task_id)) task_kill(run.task_id);
    run.task_id = 0;
    running = false;
}

static void set_result(int kind, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(result, sizeof result, fmt, ap);
    va_end(ap);
    result_kind = kind;
    redraw = true;
}

static void start_run(const char *code) {
    stop_run();
    run_gen++;
    run.state = 0;
    run.msg[0] = 0;
    run.has_win = false;
    strlcpy(run_src, code, sizeof run_src);
    term_capture_reset(capt, L[cur].input);
    if (!fs_lookup("/", "/Home/Kiln")) fs_mkdir("/", "/Home/Kiln");
    Task *t = task_create("Your program", runner, (void *)(i64)run_gen, NULL, 2 * 1024 * 1024);
    run.task_id = t ? t->id : 0;
    run.started = g_ticks;
    placed_w = placed_h = -1;
    running = t != NULL;
    ed.err_line = 0;
    set_result(running ? R_RUNNING : R_FAIL, running ? "Running your code..." : "Could not start your code (too many tasks?)");
}

// the code with comments blanked out, for "use this" checks
static bool code_uses(const char *code, const char *word) {
    int n = (int)strlen(code), wl = (int)strlen(word);
    char *s = kmalloc(n + 1);
    memcpy(s, code, n + 1);
    for (int i = 0; i < n; i++) {
        if (s[i] == '"') { i++; while (i < n && s[i] != '"' && s[i] != '\n') { if (s[i] == '\\') i++; i++; } continue; }
        if (s[i] == '/' && i + 1 < n && s[i + 1] == '/') { while (i < n && s[i] != '\n') s[i++] = ' '; continue; }
        if (s[i] == '/' && i + 1 < n && s[i + 1] == '*') {
            while (i < n && !(s[i] == '*' && i + 1 < n && s[i + 1] == '/')) s[i++] = ' ';
            if (i < n) { s[i] = ' '; if (i + 1 < n) s[i + 1] = ' '; }
            continue;
        }
    }
    bool wordy = isalnum(word[0]) || word[0] == '_';
    bool found = false;
    for (const char *q = s; (q = strstr(q, word)); q++) {
        if (wordy) {
            bool before = q > s && (isalnum(q[-1]) || q[-1] == '_');
            bool after = isalnum(q[wl]) || q[wl] == '_';
            if (before || after) continue;
        }
        found = true;
        break;
    }
    kfree(s);
    return found;
}

// trailing spaces and trailing blank lines don't count
static char *normalize(const char *s) {
    int n = (int)strlen(s);
    char *o = kmalloc(n + 2);
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] == '\r') continue;
        if (s[i] == '\n') { while (k > 0 && o[k - 1] == ' ') k--; }
        o[k++] = s[i] == '\t' ? ' ' : s[i];
    }
    while (k > 0 && (o[k - 1] == ' ' || o[k - 1] == '\n')) k--;
    o[k] = 0;
    return o;
}

static int nth_line(const char *s, int i, const char **start) {
    while (i > 0 && *s) { if (*s == '\n') i--; s++; }
    if (i > 0) return -1;
    *start = s;
    const char *e = s;
    while (*e && *e != '\n') e++;
    return (int)(e - s);
}

static int count_lines(const char *s) {
    if (!*s) return 0;
    int n = 1;
    for (; *s; s++) if (*s == '\n') n++;
    return n;
}

static bool compare_output(const char *want_raw, const char *got_raw, char *why, int cap) {
    char *want = normalize(want_raw), *got = normalize(got_raw);
    bool ok = !strcmp(want, got);
    if (!ok) {
        int nw = count_lines(want), ng = count_lines(got);
        for (int i = 0; i < MAX(nw, ng); i++) {
            const char *a = "", *b = "";
            int la = nth_line(want, i, &a), lb = nth_line(got, i, &b);
            if (la == lb && la >= 0 && !strncmp(a, b, la)) continue;
            if (lb < 0)
                snprintf(why, cap, "Your program printed %d line%s, but %d are wanted. Line %d should be:\n  %.*s",
                         ng, ng == 1 ? "" : "s", nw, i + 1, MIN(la, 60), a);
            else if (la < 0)
                snprintf(why, cap, "Your program printed more than it should. Line %d is extra:\n  %.*s", i + 1, MIN(lb, 60), b);
            else
                snprintf(why, cap, "Line %d should be:\n  %.*s\nbut it is:\n  %.*s", i + 1, MIN(la, 60), a, MIN(lb, 60), b);
            break;
        }
        if (!ng) snprintf(why, cap, "Your program didn't print anything. The first line should be:\n  %.60s", want);
    }
    kfree(want);
    kfree(got);
    return ok;
}

static void pass(void) {
    Lesson *ls = &L[cur];
    t_last_ok = true;
    if (test_mode) { set_result(R_OK, "passed"); return; }
    int gain = 0;
    bool half = used_solution || (ls->mode == M_QUIZ && quiz_tries > 0);
    if (!ls->done) {
        gain = half ? (ls->xp + 1) / 2 : ls->xp;
        ls->done = used_solution ? 2 : 1;
        int before = level_of(xp);
        xp += gain;
        bump_streak();
        last_lesson = cur;
        save();
        if (level_of(xp) > before) {
            set_result(R_OK, "%s  +%d XP\nLEVEL UP! You are now %s.\nF6 or NEXT goes on.",
                       praise[k_rand() % COUNT(praise)], gain, level_names[level_of(xp)]);
            sound_play("T200 O5 C8 E8 G8 >C8 <G8 >C2");
            return;
        }
    }
    if (gain) set_result(R_OK, "%s  +%d XP\nF6 or NEXT goes to the next lesson.", praise[k_rand() % COUNT(praise)], gain);
    else set_result(R_OK, "%s\nYou finished this one before. F6 or NEXT goes on.", praise[k_rand() % COUNT(praise)]);
    sound_play("T220 O5 C8 E8 G4");
}

static void fail(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(result, sizeof result, fmt, ap);
    va_end(ap);
    result_kind = R_FAIL;
    redraw = true;
    t_last_ok = false;
    if (!test_mode) sound_beep(196, 120);
}

static void evaluate(Window *w) {
    Lesson *ls = &L[cur];
    const char *out = capt->cap;
    char why[400];
    for (int i = 0; i < ls->nneed; i++)
        if (!code_uses(ed.s, ls->need[i])) {
            fail("Almost! This lesson wants you to use %s in your code.", ls->need[i]);
            return;
        }
    if (ls->expect && !compare_output(ls->expect, out, why, sizeof why)) {
        fail("%s", why);
        return;
    }
    for (int i = 0; i < ls->ncontains; i++)
        if (!strstr(out, ls->contains[i])) {
            fail("The output should contain:\n  %s", ls->contains[i]);
            return;
        }
    if (ls->mode == M_DRAW || ls->mode == M_FREE || ls->npix) {
        if (!w) {
            fail("Your program didn't draw anything. Graphics like Clear, Rect and Circle open a window.");
            return;
        }
        Canvas *cv = (w->flags & WF_FLIPPED) && w->front.px ? &w->front : &w->canvas;
        for (int i = 0; i < ls->npix; i++) {
            Pix *p = &ls->pix[i];
            int got = g_get(cv, p->x, p->y);
            if (got != p->color) {
                char a[24], b[24];
                color_str(p->color, a, sizeof a);
                color_str(got, b, sizeof b);
                fail("Close! The pixel at (%d, %d) should be %s, but it is %s.", p->x, p->y, a, b);
                return;
            }
        }
    }
    pass();
}

static int err_line_of(const char *msg) {
    const char *q = strstr(msg, "code:");
    if (!q) return 0;
    return (int)strtoll(q + 5, NULL, 10);
}

// the program's window goes over the lesson text, so the code and the verdict stay in view
static void place_output(Task *t) {
    Window *g = t ? t->gwin : NULL;
    if (!g || (g->w == placed_w && g->h == placed_h)) return;
    placed_w = g->w;
    placed_h = g->h;
    g->x = MAX(FRAME, win->x + (LW - g->w) / 2);
    g->y = win->y + TEXT_Y + 8;
    if (g->y + g->h > SCR_H - TICK_H - FRAME) g->y = MAX(BAR_H + FRAME, SCR_H - TICK_H - FRAME - g->h);
    wm_dirty();
}

static void poll_run(void) {
    if (!running) return;
    Lesson *ls = &L[cur];
    u64 el = g_ticks - run.started;
    Task *t = run.task_id ? task_get(run.task_id) : NULL;
    u64 limit = test_mode ? 15000 : 5000, settle = test_mode ? 4000 : 1500;
    int st = run.state;
    redraw = true;
    place_output(t);
    if (st == 0 && !t) st = 1;                        // it ended itself (Exit)
    if (st == 0) {
        if ((ls->mode == M_DRAW || ls->mode == M_FREE) && t->gwin && el > settle) {
            running = false;
            evaluate(t->gwin);                        // still running: an animation or a game
            return;
        }
        if (el > limit) {
            stop_run();
            fail("Your program was still running after %d seconds, so Kiln stopped it. Is there a loop that never ends?",
                 (int)(limit / 1000));
        }
        return;
    }
    running = false;
    if (st == 2) {
        ed.err_line = err_line_of(run.msg);
        const char *m = run.msg;
        if (!strncmp(m, "code:", 5)) {               // "code:3:5: message" -> "line 3: message"
            const char *q = strchr(m + 5, ':');
            q = q ? strchr(q + 1, ':') : NULL;
            if (q) { fail("Compile error on line %d:\n%s", ed.err_line, q + 2); return; }
        }
        fail("Compile error:\n%s", m);
        return;
    }
    if (st == 3) {
        fail("Your program crashed:\n%s", run.msg);
        return;
    }
    evaluate(t ? t->gwin : NULL);
}

// ------------------------------------------------------------------ moving between lessons

static void keep_draft(void) {
    if (screen != 1 || L[cur].mode == M_QUIZ) return;
    Lesson *ls = &L[cur];
    kfree(ls->draft);
    ls->draft = kstrdup(ed.s);
}

static void open_lesson(int i) {
    keep_draft();
    stop_run();
    cur = CLAMP(i, 0, nl - 1);
    Lesson *ls = &L[cur];
    screen = 1;
    hints_shown = 0;
    sol_armed = used_solution = false;
    quiz_wrong = quiz_tries = 0;
    quiz_done = false;
    lscroll = 0;
    result_kind = R_NONE;
    result[0] = 0;
    if (capt) term_capture_reset(capt, NULL);   // no output left over from the last lesson
    ed_set(ls->draft ? ls->draft : ls->start);
    layout();
    map_unit = ls->unit;
    map_sel = cur - U[ls->unit].first;
    if (!test_mode) { last_lesson = cur; }
    redraw = true;
}

static void to_map(void) {
    keep_draft();
    stop_run();
    screen = 0;
    if (!test_mode) save();
    redraw = true;
}

static int next_todo(void) {
    int from = last_lesson >= 0 ? last_lesson : 0;
    for (int k = 0; k < nl; k++) {
        int i = (from + k) % nl;
        if (!L[i].done) return i;
    }
    return 0;
}

static void show_hint(void) {
    Lesson *ls = &L[cur];
    if (hints_shown >= ls->nhint) {
        set_result(R_INFO, ls->nhint ? "No more hints. F3 shows the solution." : "This one has no hints. F3 shows the solution.");
        return;
    }
    hints_shown++;
    layout();
    lscroll = MAX(0, ndl - TEXT_ROWS);
    set_result(R_INFO, "Hint %d of %d is under the task, on the left.", hints_shown, ls->nhint);
}

static void show_solution(void) {
    Lesson *ls = &L[cur];
    if (ls->mode == M_QUIZ || !ls->solution) return;
    if (!sol_armed && !ls->done) {
        sol_armed = true;
        set_result(R_INFO, "Press F3 again to put the solution in the editor. Solving it after that gives half XP.");
        return;
    }
    keep_draft();
    ed_set(ls->solution);
    used_solution = !ls->done;
    sol_armed = false;
    set_result(R_INFO, "This is one way to solve it. Read it, change it if you like, then press F5.");
}

static void quiz_pick(int i) {
    Lesson *ls = &L[cur];
    if (i < 0 || i >= ls->nchoice) return;
    if (quiz_done) { set_result(R_INFO, "You answered this one. F6 or NEXT goes on."); return; }
    if (i == ls->answer) {
        quiz_done = true;
        layout();
        if (ls->why) lscroll = MAX(0, ndl - TEXT_ROWS);
        pass();
    } else {
        if (!(quiz_wrong & (1 << i))) quiz_tries++;
        quiz_wrong |= 1 << i;
        fail("Not quite. Try another answer.");
    }
}

// ------------------------------------------------------------------ drawing

static void button(Canvas *c, int x, int y, const char *label, int fg, int bg) {
    int w = (int)strlen(label) * 8 + 8;
    g_rect(c, x, y, w, 11, bg);
    g_text(c, x + 4, y + 2, label, fg, -1);
    if (nbtn < 6) { btn_x[nbtn] = x; btn_w[nbtn] = w; nbtn++; }
}

static void draw_flame(Canvas *c, int x, int y, int col) {
    // a small flame for the streak
    static const char *art[8] = {
        "...1....", "...11...", "..111...", "..1111..", ".11111..", ".111111.", ".111111.", "..1111..",
    };
    for (int r = 0; r < 8; r++)
        for (int k = 0; k < 8; k++)
            if (art[r][k] == '1') g_pixel(c, x + k, y + r, r > 4 && k > 2 && k < 6 ? C_YELLOW : col);
}

static void draw_header(Canvas *c) {
    g_rect(c, 0, 0, KW, HDR, C_BLUE);
    g_rect(c, 0, 0, 48, HDR, col_clay);
    g_text(c, 8, 3, "KILN", C_WHITE, -1);
    Lesson *ls = &L[cur];
    Unit *u = &U[ls->unit];
    char t[96];
    snprintf(t, sizeof t, "%d. %s  -  lesson %d of %d", ls->unit + 1, u->name, cur - u->first + 1, u->count);
    g_textn(c, 56, 3, t, 46, C_WHITE, -1);
    snprintf(t, sizeof t, "XP %d", xp);
    int x = KW - 8 - (int)strlen(t) * 8 - 40;
    g_text(c, x, 3, t, C_YELLOW, -1);
    draw_flame(c, KW - 36, 3, C_ORANGE);
    snprintf(t, sizeof t, "%d", streak);
    g_text(c, KW - 24, 3, t, C_WHITE, -1);
}

static void draw_text_line(Canvas *c, int x, int y, DLine *d) {
    if (d->kind == DK_CODE) {
        g_rect(c, 4, y - 1, LW - 8, LINE_H, col_code_bg);
        bool inc = false;
        draw_code_line(c, x, y + 1, d->s, d->n, 0, LCOLS, &inc);
        if (d->n > LCOLS) g_char(c, LW - 10, y + 1, 0xAF, C_DKGRAY, -1);
        return;
    }
    if (d->kind == DK_HEAD) {
        g_rect(c, 4, y, d->n * 8 + 8, 9, d->color);
        g_textn(c, x + 4, y + 1, d->s, d->n, C_WHITE, -1);
        g_hline(c, 4, LW - 6, y + 8, d->color);
        return;
    }
    int px = x;
    if (d->kind == DK_BULLET) { g_char(c, px, y + 1, 0x07, C_RED, -1); px += 16; }
    if (d->kind == DK_INDENT) px += 16;
    bool code = d->code_in;
    for (int i = 0; i < d->n; i++) {
        u8 ch = (u8)d->s[i];
        if (ch == '`') { code = !code; continue; }
        if (code) {
            g_rect(c, px, y, 8, 9, col_code_bg);
            g_char(c, px, y + 1, ch, C_RED, -1);
        } else if (ch != ' ') g_char(c, px, y + 1, ch, d->color, -1);
        px += 8;
    }
}

static void draw_lesson_text(Canvas *c) {
    Lesson *ls = &L[cur];
    g_rect(c, 0, HDR, LW, FOOT_Y - HDR, col_paper);
    // the title, with a check mark once it's done
    g_text16(c, 8, HDR + 5, ls->title, C_RED, -1);
    if (ls->done) g_text16(c, 8 + ((int)strlen(ls->title) + 1) * 8, HDR + 5, "\xFB", C_GREEN, -1);
    g_hline(c, 8, LW - 8, HDR + 22, GRAY(18));
    for (int r = 0; r < TEXT_ROWS; r++) {
        int i = lscroll + r;
        if (i >= ndl) break;
        draw_text_line(c, 8, TEXT_Y + r * LINE_H, &dl[i]);
    }
    // scroll marks
    if (lscroll > 0) g_char(c, LW - 10, TEXT_Y, 0x1E, C_RED, -1);
    if (lscroll + TEXT_ROWS < ndl) g_char(c, LW - 10, FOOT_Y - 10, 0x1F, C_RED, -1);
    g_vline(c, LW + 1, HDR, FOOT_Y, GRAY(16));
}

static void draw_editor(Canvas *c) {
    g_rect(c, RX, ED_Y, RW, ED_H, C_WHITE);
    g_rect(c, RX, ED_Y, GUT * 8 + 2, ED_H, GRAY(20));
    int cl = line_of(ed.cur), ccol = ed.cur - ln_start(ed.cur);
    bool inc = false;
    int pos = 0, li = 0;
    int tx = RX + GUT * 8 + 4;
    bool blink = (g_ticks / 500) % 2 == 0 || g_ticks - last_key_tick < 600;
    bool focused = win_focused() == win;
    while (pos <= ed.len) {
        int e = pos;
        while (e < ed.len && ed.s[e] != '\n') e++;
        int row = li - ed.top;
        if (row >= ED_ROWS) break;
        if (row >= 0) {
            int py = ED_Y + 2 + row * 8;
            if (li + 1 == ed.err_line) g_rect(c, RX + GUT * 8 + 2, py, RW - GUT * 8 - 2, 8, col_errline);
            else if (li == cl) g_rect(c, RX + GUT * 8 + 2, py, RW - GUT * 8 - 2, 8, GRAY(22));
            char num[8];
            snprintf(num, sizeof num, "%2d", li + 1);
            g_text(c, RX + 2, py, num, li == cl ? C_BLUE : C_DKGRAY, -1);
            draw_code_line(c, tx, py, ed.s + pos, e - pos, ed.left, ED_COLS, &inc);
            if (li == cl && focused && blink && ccol >= ed.left && ccol < ed.left + ED_COLS) {
                int px = tx + (ccol - ed.left) * 8;
                g_rect(c, px, py, 8, 8, C_BLUE);
                u8 ch = ed.cur < ed.len && ed.s[ed.cur] != '\n' ? (u8)ed.s[ed.cur] : ' ';
                g_char(c, px, py, ch, C_YELLOW, -1);
            }
        } else {
            static u8 hl[512];
            inc = highlight(ed.s + pos, MIN(e - pos, 512), inc, hl);
        }
        li++;
        pos = e + 1;
    }
    g_box(c, RX, ED_Y, RW, ED_H, GRAY(16));
    if (ed.left > 0) g_char(c, RX + 4, ED_Y + ED_H - 10, 0x11, C_RED, -1);     // scrolled sideways
}

static void draw_wrapped(Canvas *c, int x, int y, int cols, int maxrows, const char *s, int fg) {
    int row = 0;
    while (*s && row < maxrows) {
        const char *e = s;
        while (*e && *e != '\n') e++;
        int n = (int)(e - s);
        do {
            int take = MIN(n, cols);
            if (take < n) {                       // break at a space if one is near
                int b = take;
                while (b > cols / 2 && s[b] != ' ') b--;
                if (s[b] == ' ') take = b;
            }
            g_textn(c, x, y + row * 9, s, take, fg, -1);
            row++;
            s += take;
            n -= take;
            while (n > 0 && *s == ' ') { s++; n--; }
        } while (n > 0 && row < maxrows);
        s = *e ? e + 1 : e;
    }
}

static int wrapped_rows(const char *s, int cols) {
    int rows = 0;
    while (*s) {
        const char *e = s;
        while (*e && *e != '\n') e++;
        int n = (int)(e - s);
        rows += MAX(1, (n + cols - 1) / cols);
        s = *e ? e + 1 : e;
    }
    return rows;
}

static void draw_result(Canvas *c, int y_bottom) {
    if (result_kind == R_NONE) return;
    int cols = RW / 8 - 2;
    int rows = MIN(wrapped_rows(result, cols), 8);
    int h = rows * 9 + 6;
    int y = y_bottom - h;
    int bg = result_kind == R_OK ? col_ok_bg : result_kind == R_FAIL ? col_err_bg : result_kind == R_RUNNING ? GRAY(21) : GRAY(22);
    int fg = result_kind == R_OK ? C_GREEN : result_kind == R_FAIL ? C_RED : C_BLUE;
    g_rect(c, RX, y, RW, h, bg);
    g_rect(c, RX, y, 3, h, fg);
    draw_wrapped(c, RX + 8, y + 4, cols, rows, result, fg);
}

static void draw_output(Canvas *c) {
    int y = OUT_Y, h = FOOT_Y - OUT_Y - 2;
    g_rect(c, RX, y, RW, 10, C_BLUE);
    g_text(c, RX + 4, y + 1, L[cur].mode == M_QUIZ ? "RESULT" : L[cur].input ? "OUTPUT (typed input is fed in)" : "OUTPUT", C_WHITE, -1);
    if (running) g_text(c, RX + RW - 8 * 11, y + 1, ((g_ticks / 300) % 2) ? "running..." : "running.. ", C_YELLOW, -1);
    g_rect(c, RX, y + 10, RW, h - 10, C_WHITE);
    g_box(c, RX, y, RW, h, GRAY(16));
    // the captured output, character-wrapped, newest lines at the bottom
    int cols = RW / 8 - 1;
    int res_h = 0;
    if (result_kind != R_NONE) res_h = MIN(wrapped_rows(result, RW / 8 - 2), 8) * 9 + 6;
    int rows = (h - 12 - res_h) / 9;
    const char *s = capt ? capt->cap : "";
    static const char *starts[512];
    static int lens[512];
    int n = 0;
    for (const char *p = s; *p && n < 512;) {
        const char *e = p;
        while (*e && *e != '\n') e++;
        int len = (int)(e - p);
        do {
            int take = MIN(len, cols);
            if (n == 512) break;
            starts[n] = p;
            lens[n++] = take;
            p += take;
            len -= take;
        } while (len > 0);
        p = *e ? e + 1 : e;
    }
    int first = MAX(0, n - rows);
    for (int i = first; i < n; i++) g_textn(c, RX + 4, y + 13 + (i - first) * 9, starts[i], lens[i], C_BLACK, -1);
    if (!n && result_kind == R_NONE)
        g_text(c, RX + 4, y + 14, L[cur].mode == M_QUIZ ? "" : "Press F5 (or RUN) to run your code.", C_DKGRAY, -1);
    draw_result(c, y + h - 1);
}

static void draw_quiz(Canvas *c) {
    Lesson *ls = &L[cur];
    g_rect(c, RX, ED_Y, RW, BTN_Y - ED_Y + 12, col_paper);
    g_text(c, RX + 6, ED_Y + 6, "Pick an answer: click it or press 1-4", C_DKGRAY, -1);
    int y = ED_Y + 22;
    int cols = (RW - 52) / 8;
    for (int i = 0; i < ls->nchoice; i++) {
        int rows = MIN(wrapped_rows(ls->choice[i], cols), 4);
        int h = rows * 9 + 10;
        bool wrong = quiz_wrong & (1 << i), right = quiz_done && i == ls->answer;
        int bg = right ? col_ok_bg : wrong ? col_err_bg : GRAY(22);
        int fg = right ? C_GREEN : wrong ? C_RED : C_BLUE;
        g_rect(c, RX + 4, y, RW - 8, h, bg);
        g_box(c, RX + 4, y, RW - 8, h, right ? C_GREEN : wrong ? C_RED : GRAY(17));
        g_rect(c, RX + 8, y + 4, 16, 11, fg);
        char num[2] = { (char)('1' + i), 0 };
        g_text(c, RX + 12, y + 6, num, C_WHITE, -1);
        draw_wrapped(c, RX + 30, y + 6, cols, rows, ls->choice[i], fg);
        if (right) g_char(c, RX + RW - 18, y + 6, 0xFB, C_GREEN, -1);
        y += h + 6;
    }
}

static void draw_buttons(Canvas *c) {
    Lesson *ls = &L[cur];
    nbtn = 0;
    int y = BTN_Y, x = RX;
    g_rect(c, RX, y - 1, RW, 13, col_paper);
    if (ls->mode == M_QUIZ) {
        button(c, x, y, "< BACK", C_WHITE, C_DKGRAY);
        x += btn_w[nbtn - 1] + 4;
        btn_x[nbtn] = btn_w[nbtn] = 0; nbtn++;            // keep the indexes the same as for code
        btn_x[nbtn] = btn_w[nbtn] = 0; nbtn++;
        btn_x[nbtn] = btn_w[nbtn] = 0; nbtn++;
        button(c, KW - 56, y, "NEXT >", C_BLACK, quiz_done ? C_YELLOW : GRAY(19));
        return;
    }
    button(c, x, y, "RUN F5", C_WHITE, C_GREEN); x += btn_w[nbtn - 1] + 4;
    button(c, x, y, "HINT F2", C_WHITE, C_PURPLE); x += btn_w[nbtn - 1] + 4;
    button(c, x, y, "SOLUTION", C_WHITE, C_DKGRAY); x += btn_w[nbtn - 1] + 4;
    button(c, x, y, "RESET", C_WHITE, C_RED);
    button(c, KW - 56, y, "NEXT >", C_BLACK, ls->done ? C_YELLOW : GRAY(19));
}

static void draw_footer(Canvas *c, const char *keys) {
    g_rect(c, 0, FOOT_Y, KW, KH - FOOT_Y, C_CYAN);
    g_textn(c, 4, FOOT_Y + 1, keys, KW / 8 - 1, C_WHITE, -1);
}

static void draw_lesson(Canvas *c) {
    g_clear(c, col_paper);
    draw_header(c);
    draw_lesson_text(c);
    if (L[cur].mode == M_QUIZ) draw_quiz(c);
    else draw_editor(c);
    draw_buttons(c);
    draw_output(c);
    draw_footer(c, L[cur].mode == M_QUIZ ? " 1-4 answer  F6 next  Shift+F6 back  PgUp/PgDn scroll text  Esc map"
                                         : " F5 run  F2 hint  F3 solution  Ctrl+R reset  F6 next  Shift+F6 back  Esc map");
}

static void draw_map(Canvas *c) {
    g_clear(c, col_paper);
    // header
    g_rect(c, 0, 0, KW, 44, C_BLUE);
    g_rect(c, 0, 0, 116, 44, col_clay);
    g_text_big(c, 12, 10, "KILN", C_WHITE, 3);
    g_text16(c, 128, 6, "Learn Clay by writing it", C_WHITE, -1);
    g_text(c, 128, 26, "lessons, code challenges and quizzes", C_LTCYAN, -1);
    // stats
    char t[64];
    int lv = level_of(xp);
    int sx = KW - 196;
    g_rect(c, sx, 6, 60, 32, C_WHITE);
    g_text(c, sx + 6, 10, "XP", C_DKGRAY, -1);
    snprintf(t, sizeof t, "%d", xp);
    g_text16(c, sx + 6, 20, t, C_BLUE, -1);
    g_rect(c, sx + 64, 6, 66, 32, C_WHITE);
    g_text(c, sx + 70, 10, "LEVEL", C_DKGRAY, -1);
    snprintf(t, sizeof t, "%d", lv + 1);
    g_text16(c, sx + 70, 20, t, C_BLUE, -1);
    g_rect(c, sx + 134, 6, 58, 32, C_WHITE);
    g_text(c, sx + 140, 10, "STREAK", C_DKGRAY, -1);
    draw_flame(c, sx + 140, 24, streak ? C_ORANGE : C_LTGRAY);
    snprintf(t, sizeof t, "%d", streak);
    g_text16(c, sx + 152, 20, t, C_BLUE, -1);
    // progress
    int done = total_done();
    int py = 50;
    snprintf(t, sizeof t, "%s  -  %d of %d lessons done", level_names[lv], done, nl);
    g_text(c, 10, py, t, C_BLUE, -1);
    int nextlv = (lv + 1) * 100;
    if (lv < COUNT(level_names) - 1) {
        snprintf(t, sizeof t, "%d XP to level %d", nextlv - xp, lv + 2);
        g_text(c, KW - 10 - (int)strlen(t) * 8, py, t, C_DKGRAY, -1);
    }
    g_rect(c, 10, py + 11, KW - 20, 6, GRAY(19));
    if (nl) g_rect(c, 10, py + 11, (KW - 20) * done / nl, 6, C_GREEN);
    // units
    int uy = 76;
    g_text(c, 10, uy, "UNITS", C_RED, -1);
    for (int i = 0; i < nu; i++) {
        int y = uy + 12 + i * 15;
        int ud = 0;
        for (int k = 0; k < U[i].count; k++) if (L[U[i].first + k].done) ud++;
        bool sel = i == map_unit;
        if (sel) g_rect(c, 6, y - 2, 226, 13, C_BLUE);
        snprintf(t, sizeof t, "%2d %.20s", i + 1, U[i].name);
        g_text(c, 10, y + 1, t, sel ? C_WHITE : C_BLUE, -1);
        snprintf(t, sizeof t, "%d/%d", ud, U[i].count);
        bool all = ud == U[i].count && U[i].count;
        g_text(c, 222 - (int)strlen(t) * 8 - (all ? 10 : 0), y + 1, t, sel ? C_LTCYAN : C_DKGRAY, -1);
        if (all) g_char(c, 214, y + 1, 0xFB, sel ? C_LTGREEN : C_GREEN, -1);
    }
    // the lessons of the chosen unit
    int lx = 244;
    Unit *u = &U[map_unit];
    snprintf(t, sizeof t, "UNIT %d: %s", map_unit + 1, u->name);
    g_text(c, lx, uy, t, C_RED, -1);
    int nxt = next_todo();
    for (int k = 0; k < u->count; k++) {
        int i = u->first + k;
        Lesson *ls = &L[i];
        int y = uy + 12 + k * 22;
        bool sel = k == map_sel;
        g_rect(c, lx, y - 3, KW - lx - 8, 19, sel ? C_BLUE : GRAY(22));
        if (!sel) g_box(c, lx, y - 3, KW - lx - 8, 19, GRAY(19));
        int fg = sel ? C_WHITE : C_BLUE;
        if (ls->done) g_char(c, lx + 6, y + 3, 0xFB, sel ? C_LTGREEN : C_GREEN, -1);
        else if (i == nxt) g_char(c, lx + 6, y + 3, 0x10, sel ? C_YELLOW : C_RED, -1);
        else g_char(c, lx + 6, y + 3, 0xF9, sel ? C_LTCYAN : C_DKGRAY, -1);
        snprintf(t, sizeof t, "%d.%d  %s", map_unit + 1, k + 1, ls->title);
        g_textn(c, lx + 20, y + 3, t, 36, fg, -1);
        if (ls->mode == M_QUIZ) snprintf(t, sizeof t, "QUIZ +%d", ls->xp);
        else snprintf(t, sizeof t, "+%d XP", ls->xp);
        g_text(c, KW - 16 - (int)strlen(t) * 8, y + 3, t, sel ? C_YELLOW : (ls->mode == M_QUIZ ? C_PURPLE : C_DKGRAY), -1);
    }
    // continue
    nbtn = 0;
    int by = uy + 12 + u->count * 22 + 6;
    if (by < FOOT_Y - 30) {
        snprintf(t, sizeof t, "CONTINUE: %.30s >", L[nxt].title);
        button(c, lx, by, t, C_BLACK, C_YELLOW);
    }
    // a look at the chosen lesson: the start of its text
    Lesson *pl = &L[u->first + map_sel];
    int py0 = by + 22, ph = FOOT_Y - 8 - py0;
    if (ph > 40) {
        char pv[640];
        int n = 0;
        bool nl_ = false;
        for (const char *q = pl->body; *q && n < (int)sizeof pv - 1; q++) {
            if (*q == '\x01') {                      // examples are left out; they end a paragraph
                while (*q && *q != '\n') q++;
                if (n && pv[n - 1] == ' ') pv[n - 1] = '\n';
                nl_ = true;
                if (!*q) break;
                continue;
            }
            if (*q == '`') continue;
            if (*q == '\n') {
                if (nl_ && n && pv[n - 1] != '\n') pv[n - 1] = '\n';
                else if (n && pv[n - 1] != '\n') pv[n++] = ' ';
                nl_ = true;
                continue;
            }
            nl_ = false;
            pv[n++] = *q;
        }
        pv[n] = 0;
        g_rect(c, lx, py0, KW - lx - 8, ph, GRAY(22));
        g_rect(c, lx, py0, 3, ph, col_clay);
        g_textn(c, lx + 10, py0 + 6, pl->title, 40, C_RED, -1);
        draw_wrapped(c, lx + 10, py0 + 20, (KW - lx - 28) / 8, (ph - 26) / 9, pv, C_BLUE);
    }
    if (t_index >= nl && nl) {
        snprintf(t, sizeof t, "self-test: %d passed, %d failed, %d warnings", t_pass, t_fail, t_warn);
        g_text(c, 10, FOOT_Y - 12, t, t_fail ? C_RED : C_GREEN, -1);
    }
    draw_footer(c, " Up/Down lesson  Left/Right/Tab unit  Enter open  C continue  Esc close");
}

static void render(void) {
    Canvas *c = &win->canvas;
    if (screen == 0) draw_map(c);
    else draw_lesson(c);
    c->dirty = true;
}

// ------------------------------------------------------------------ input

static void lesson_key(Event *ev) {
    int k = ev->key;
    bool ctrl = ev->mods & MOD_CTRL, shift = ev->mods & MOD_SHIFT;
    Lesson *ls = &L[cur];
    last_key_tick = g_ticks;
    if (k == KEY_ESC) { to_map(); return; }
    if (k == KEY_F6) {
        if (shift) { if (cur > 0) open_lesson(cur - 1); }
        else if (cur + 1 < nl) open_lesson(cur + 1);
        else to_map();
        return;
    }
    if ((k == KEY_PGUP || k == KEY_PGDN) && (ctrl || ls->mode == M_QUIZ)) {
        lscroll = CLAMP(lscroll + (k == KEY_PGUP ? -(TEXT_ROWS - 2) : TEXT_ROWS - 2), 0, MAX(0, ndl - TEXT_ROWS));
        return;
    }
    if (ls->mode == M_QUIZ) {
        if (k >= '1' && k <= '5') quiz_pick(k - '1');
        else if (k == KEY_ENTER && quiz_done && cur + 1 < nl) open_lesson(cur + 1);
        return;
    }
    if (k == KEY_F5 || (ctrl && k == KEY_ENTER)) { start_run(ed.s); return; }
    if (k == KEY_F2) { show_hint(); return; }
    if (k == KEY_F3) { show_solution(); return; }
    if (ctrl && (k == 'r' || k == 'R')) {
        ed_set(ls->start);
        set_result(R_INFO, "The starting code is back.");
        return;
    }
    ed_key(k, ev->mods);
}

static void lesson_click(int x, int y) {
    Lesson *ls = &L[cur];
    if (y >= BTN_Y - 1 && y < BTN_Y + 12) {
        for (int i = 0; i < nbtn; i++) {
            if (!btn_w[i] || x < btn_x[i] || x >= btn_x[i] + btn_w[i]) continue;
            if (ls->mode == M_QUIZ) {
                if (i == 0) { if (cur > 0) open_lesson(cur - 1); }
                else if (i == 4) { if (cur + 1 < nl) open_lesson(cur + 1); else to_map(); }
                return;
            }
            switch (i) {
            case 0: start_run(ed.s); break;
            case 1: show_hint(); break;
            case 2: show_solution(); break;
            case 3: ed_set(ls->start); set_result(R_INFO, "The starting code is back."); break;
            case 4: if (cur + 1 < nl) open_lesson(cur + 1); else to_map(); break;
            }
            return;
        }
        return;
    }
    if (y < HDR && x < 48) { to_map(); return; }
    if (ls->mode == M_QUIZ && x >= RX && y >= ED_Y + 22 && y < BTN_Y) {
        int yy = ED_Y + 22, cols = (RW - 52) / 8;
        for (int i = 0; i < ls->nchoice; i++) {
            int h = MIN(wrapped_rows(ls->choice[i], cols), 4) * 9 + 10;
            if (y >= yy && y < yy + h) { quiz_pick(i); return; }
            yy += h + 6;
        }
        return;
    }
    if (ls->mode != M_QUIZ && x >= RX && y >= ED_Y && y < ED_Y + ED_H) {
        ed_click(x, y);
        last_key_tick = g_ticks;
    }
}

static void map_key(Event *ev) {
    int k = ev->key;
    Unit *u = &U[map_unit];
    if (k == KEY_UP) {
        if (map_sel > 0) map_sel--;
        else if (map_unit > 0) { map_unit--; map_sel = U[map_unit].count - 1; }
    } else if (k == KEY_DOWN) {
        if (map_sel + 1 < u->count) map_sel++;
        else if (map_unit + 1 < nu) { map_unit++; map_sel = 0; }
    } else if (k == KEY_LEFT || (k == KEY_TAB && (ev->mods & MOD_SHIFT))) {
        map_unit = (map_unit + nu - 1) % nu; map_sel = 0;
    } else if (k == KEY_RIGHT || k == KEY_TAB) {
        map_unit = (map_unit + 1) % nu; map_sel = 0;
    } else if (k == KEY_ENTER || k == ' ') {
        open_lesson(U[map_unit].first + map_sel);
    } else if (k == 'c' || k == 'C') {
        open_lesson(next_todo());
    }
    map_sel = CLAMP(map_sel, 0, MAX(0, U[map_unit].count - 1));
}

static void map_click(int x, int y) {
    int uy = 76;
    if (x < 236 && y >= uy + 10) {
        int i = (y - uy - 10) / 15;
        if (i >= 0 && i < nu) { map_unit = i; map_sel = 0; }
        return;
    }
    for (int i = 0; i < nbtn; i++)
        if (x >= btn_x[i] && x < btn_x[i] + btn_w[i] && y >= uy + 12 + U[map_unit].count * 22 + 6 && y < uy + 12 + U[map_unit].count * 22 + 18) {
            open_lesson(next_todo());
            return;
        }
    if (x >= 244 && y >= uy + 9) {
        int k = (y - uy - 9) / 22;
        if (k >= 0 && k < U[map_unit].count) open_lesson(U[map_unit].first + k);
    }
}

// ------------------------------------------------------------------ self-test

static void test_log_result(void) {
    Lesson *ls = &L[cur];
    if (t_phase == 0) {
        if (t_last_ok) { t_pass++; klog("KILN PASS %d %s", cur + 1, ls->title); }
        else {
            t_fail++;
            char one[160];
            int n = 0;
            for (const char *q = result; *q && n < 150; q++) one[n++] = *q == '\n' ? '|' : *q;
            one[n] = 0;
            klog("KILN FAIL %d %s :: %s", cur + 1, ls->title, one);
            char add[80];
            snprintf(add, sizeof add, "%d ", cur + 1);
            strlcat(t_fails, add, sizeof t_fails);
        }
    } else if (t_last_ok) {
        t_warn++;
        klog("KILN WARN %d %s :: the starting code already passes", cur + 1, ls->title);
    }
}

static void test_step(void) {
    if (running) return;
    if (t_index >= 0) {
        test_log_result();
        stop_run();
        Lesson *ls = &L[cur];
        // after the solution, run the starter once: it should not pass on its own
        if (t_phase == 0 && ls->mode != M_QUIZ) {
            t_phase = 1;
            ed_set(ls->start);
            t_last_ok = false;
            start_run(ed.s);
            return;
        }
    }
    t_phase = 0;
    for (;;) {
        t_index++;
        if (t_index >= nl) {
            klog("KILN TEST DONE: %d passed, %d failed, %d warnings, %d lessons in %d units. failed: %s",
                 t_pass, t_fail, t_warn, nl, nu, t_fails[0] ? t_fails : "none");
            test_mode = false;
            screen = 0;
            redraw = true;
            return;
        }
        open_lesson(t_index);
        Lesson *ls = &L[cur];
        if (ls->mode == M_QUIZ) {
            if (ls->nchoice >= 2 && ls->answer < ls->nchoice && ls->why) { t_pass++; klog("KILN PASS %d %s (quiz)", cur + 1, ls->title); }
            else { t_fail++; klog("KILN FAIL %d %s :: quiz needs 2+ choices, a starred answer and @why", cur + 1, ls->title); }
            continue;
        }
        if (!ls->solution) { t_fail++; klog("KILN FAIL %d %s :: no solution", cur + 1, ls->title); continue; }
        ed_set(ls->solution);
        t_last_ok = false;
        start_run(ed.s);
        return;
    }
}

// ------------------------------------------------------------------ the task

static void kiln_task(void *arg) {
    test_mode = (int)(i64)arg == 1;
    t_index = -1;
    t_pass = t_fail = t_warn = 0;
    t_fails[0] = 0;
    col_ok_bg = gfx_rgb(205, 240, 205);
    col_err_bg = gfx_rgb(255, 218, 218);
    col_clay = gfx_rgb(175, 85, 45);
    col_errline = gfx_rgb(255, 190, 190);
    col_code_bg = GRAY(21);
    col_paper = C_WHITE;
    if (!capt) capt = term_capture_new(CAP_SIZE);
    L = kcalloc(sizeof(Lesson) * MAXL);
    ed.s = kmalloc(CODE_MAX + 2);
    ed.s[0] = 0;
    ed.len = 0;
    dtext = NULL;
    FsNode *f = fs_lookup("/", "/Docs/Kiln.txt");
    if (f && !f->dir) parse((const char *)f->data, f->size);
    win = win_create(g_cur, "Kiln", -1, -1, KW, KH, WF_CLOSE_EV);
    if (!win) return;
    win->x = FRAME;
    win->y = BAR_H + FRAME;
    strlcpy(win->tab_name, "Kiln", sizeof win->tab_name);
    win_focus(win);
    wm_dirty();
    if (!nl) {
        g_clear(&win->canvas, C_WHITE);
        g_text(&win->canvas, 16, 16, "Kiln could not find its lessons in /Docs/Kiln.txt.", C_RED, -1);
        win->canvas.dirty = true;
        for (;;) {
            Event ev;
            while (win_poll(win, &ev)) if (ev.type == EV_CLOSE || (ev.type == EV_KEY && ev.key == KEY_ESC)) return;
            task_sleep(100);
        }
    }
    load();
    screen = 0;
    map_unit = last_lesson >= 0 ? L[last_lesson].unit : L[next_todo()].unit;
    map_sel = 0;
    int nx = next_todo();
    if (L[nx].unit == map_unit) map_sel = nx - U[map_unit].first;
    cur = nx;
    if (test_mode) klog("KILN TEST START: %d lessons in %d units", nl, nu);
    redraw = true;
    for (;;) {
        Event ev;
        bool any = false;
        while (win_poll(win, &ev)) {
            any = true;
            switch (ev.type) {
            case EV_CLOSE:
                stop_run();
                keep_draft();
                save();
                return;
            case EV_KEY:
                if (test_mode) break;
                if (screen == 0) {
                    if (ev.key == KEY_ESC) { stop_run(); save(); return; }
                    map_key(&ev);
                } else lesson_key(&ev);
                break;
            case EV_MDOWN:
                if (test_mode || ev.key != 1) break;
                if (screen == 0) map_click(ev.x, ev.y);
                else lesson_click(ev.x, ev.y);
                break;
            case EV_WHEEL:
                if (screen == 1) {
                    if (win->mx < LW || L[cur].mode == M_QUIZ)
                        lscroll = CLAMP(lscroll - ev.wheel * 3, 0, MAX(0, ndl - TEXT_ROWS));
                    else {
                        ed.top = CLAMP(ed.top - ev.wheel * 3, 0, MAX(0, nlines() - ED_ROWS));
                    }
                }
                break;
            }
        }
        if (any) redraw = true;
        poll_run();
        if (test_mode) test_step();
        int blink = (int)(g_ticks / 500) % 2;
        if (screen == 1 && blink != last_blink) { last_blink = blink; redraw = true; }
        if (redraw) {
            redraw = false;
            render();
        }
        task_sleep(running || test_mode ? 20 : (any ? 10 : 40));
    }
}

void kiln_open(int mode) {
    Window *w = win_find_named("Kiln");
    if (w) {
        win_focus(w);
        return;
    }
    task_create("Kiln", kiln_task, (void *)(i64)mode, NULL, 256 * 1024);
}
