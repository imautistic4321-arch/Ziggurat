// edit.c - the code editor: Clay syntax colors, undo/redo, selection with
// keyboard and mouse, find, go to line, and F5 to save and run.
#include "kernel.h"

#define CW 8
#define CH 8
#define GUTTER 5              // characters
#define UNDO_MAX 60

typedef struct {
    char *s;
    int len, cap;
} Line;

typedef struct {
    char *text;
    int cx, cy;
} Snap;

typedef struct {
    Window *win;
    char path[256];
    Line *lines;
    int n, cap;
    int cx, cy;               // cursor
    int want_x;               // column to keep when moving up/down
    int top, left;            // scroll
    int sx, sy;               // selection anchor
    bool sel;
    bool dirty;
    bool clay;                // highlight as Clay
    Snap undo[UNDO_MAX], redo[UNDO_MAX];
    int nundo, nredo;
    int last_op;              // merge typing into one undo step
    char status[160];
    int status_col;
    u64 status_time;
    // prompt in the status bar
    int mode;                 // 0 none, 1 find, 2 goto, 3 save as
    char input[128];
    int input_len;
    char find[128];
    bool quit_armed;
    bool dragging;
    u64 last_click;
    int click_count;
} Ed;

void edit_open_tab(const char *path, Window *join);
static char *clipboard;
static int clip_len;

static int abs_i(int v) { return v < 0 ? -v : v; }

// ------------------------------------------------------------------ buffer

static void line_reserve(Line *l, int need) {
    if (need + 1 <= l->cap) return;
    int nc = MAX(need + 1, l->cap * 2);
    if (nc < 16) nc = 16;
    char *ns = kmalloc(nc);
    if (l->s) memcpy(ns, l->s, l->len);
    kfree(l->s);
    l->s = ns;
    l->cap = nc;
}

static void lines_reserve(Ed *e, int need) {
    if (need <= e->cap) return;
    int nc = MAX(need, e->cap * 2);
    if (nc < 64) nc = 64;
    Line *nl = kcalloc(sizeof(Line) * nc);
    if (e->lines) memcpy(nl, e->lines, sizeof(Line) * e->n);
    kfree(e->lines);
    e->lines = nl;
    e->cap = nc;
}

static void insert_line(Ed *e, int at, const char *s, int len) {
    lines_reserve(e, e->n + 1);
    memmove(e->lines + at + 1, e->lines + at, sizeof(Line) * (e->n - at));
    Line *l = &e->lines[at];
    memset(l, 0, sizeof *l);
    line_reserve(l, len);
    memcpy(l->s, s, len);
    l->len = len;
    e->n++;
}

static void delete_line(Ed *e, int at) {
    kfree(e->lines[at].s);
    memmove(e->lines + at, e->lines + at + 1, sizeof(Line) * (e->n - at - 1));
    e->n--;
}

static void clear_all(Ed *e) {
    for (int i = 0; i < e->n; i++) kfree(e->lines[i].s);
    e->n = 0;
}

static void set_text(Ed *e, const char *s, int len) {
    clear_all(e);
    const char *p = s, *end = s + len;
    for (;;) {
        const char *nl = p;
        while (nl < end && *nl != '\n') nl++;
        int l = (int)(nl - p);
        if (l && p[l - 1] == '\r') l--;
        insert_line(e, e->n, p, l);
        if (nl >= end) break;
        p = nl + 1;
    }
    if (!e->n) insert_line(e, 0, "", 0);
}

static char *get_text(Ed *e, int *out_len) {
    int total = 0;
    for (int i = 0; i < e->n; i++) total += e->lines[i].len + 1;
    char *s = kmalloc(total + 1);
    int o = 0;
    for (int i = 0; i < e->n; i++) {
        memcpy(s + o, e->lines[i].s, e->lines[i].len);
        o += e->lines[i].len;
        if (i + 1 < e->n) s[o++] = '\n';
    }
    s[o] = 0;
    if (out_len) *out_len = o;
    return s;
}

// ------------------------------------------------------------------ undo

static void snap_push(Snap *arr, int *n, Snap s) {
    if (*n == UNDO_MAX) {
        kfree(arr[0].text);
        memmove(arr, arr + 1, sizeof(Snap) * (UNDO_MAX - 1));
        (*n)--;
    }
    arr[(*n)++] = s;
}

static void clear_redo(Ed *e) {
    for (int i = 0; i < e->nredo; i++) kfree(e->redo[i].text);
    e->nredo = 0;
}

// call before changing the text. op: 1 typing, 2 deleting, 0 other (never merged)
static void checkpoint(Ed *e, int op) {
    if (op && op == e->last_op) return;
    e->last_op = op;
    Snap s = { get_text(e, NULL), e->cx, e->cy };
    snap_push(e->undo, &e->nundo, s);
    clear_redo(e);
    e->dirty = true;
}

static void restore(Ed *e, Snap s) {
    set_text(e, s.text, (int)strlen(s.text));
    e->cy = MIN(s.cy, e->n - 1);
    e->cx = MIN(s.cx, e->lines[e->cy].len);
    e->sel = false;
}

static void undo(Ed *e, bool redo) {
    Snap *from = redo ? e->redo : e->undo, *to = redo ? e->undo : e->redo;
    int *nf = redo ? &e->nredo : &e->nundo, *nt = redo ? &e->nundo : &e->nredo;
    if (!*nf) return;
    Snap cur = { get_text(e, NULL), e->cx, e->cy };
    snap_push(to, nt, cur);
    Snap s = from[--*nf];
    restore(e, s);
    kfree(s.text);
    e->last_op = 0;
    e->dirty = true;
}

// ------------------------------------------------------------------ selection

static void sel_range(Ed *e, int *y0, int *x0, int *y1, int *x1) {
    if (e->sy < e->cy || (e->sy == e->cy && e->sx < e->cx)) {
        *y0 = e->sy; *x0 = e->sx; *y1 = e->cy; *x1 = e->cx;
    } else {
        *y0 = e->cy; *x0 = e->cx; *y1 = e->sy; *x1 = e->sx;
    }
}

static bool has_sel(Ed *e) { return e->sel && (e->sx != e->cx || e->sy != e->cy); }

static char *sel_text(Ed *e, int *len) {
    int y0, x0, y1, x1;
    sel_range(e, &y0, &x0, &y1, &x1);
    int total = 0;
    for (int y = y0; y <= y1; y++) total += e->lines[y].len + 1;
    char *s = kmalloc_sys(total + 1);
    int o = 0;
    for (int y = y0; y <= y1; y++) {
        int a = y == y0 ? x0 : 0, b = y == y1 ? x1 : e->lines[y].len;
        memcpy(s + o, e->lines[y].s + a, b - a);
        o += b - a;
        if (y < y1) s[o++] = '\n';
    }
    s[o] = 0;
    *len = o;
    return s;
}

static void delete_sel(Ed *e) {
    int y0, x0, y1, x1;
    sel_range(e, &y0, &x0, &y1, &x1);
    Line *a = &e->lines[y0], *b = &e->lines[y1];
    int tail = b->len - x1;
    line_reserve(a, x0 + tail);
    memmove(a->s + x0, b->s + x1, tail);
    a->len = x0 + tail;
    for (int y = y1; y > y0; y--) delete_line(e, y);
    e->cy = y0;
    e->cx = x0;
    e->sel = false;
}

static void insert_text(Ed *e, const char *s, int len) {
    for (int i = 0; i < len; i++) {
        if (s[i] == '\n') {
            Line *l = &e->lines[e->cy];
            insert_line(e, e->cy + 1, l->s + e->cx, l->len - e->cx);
            e->lines[e->cy].len = e->cx;
            e->cy++;
            e->cx = 0;
        } else if (s[i] != '\r') {
            Line *l = &e->lines[e->cy];
            line_reserve(l, l->len + 1);
            memmove(l->s + e->cx + 1, l->s + e->cx, l->len - e->cx);
            l->s[e->cx++] = s[i] == '\t' ? ' ' : s[i];
            l->len++;
        }
    }
}

// ------------------------------------------------------------------ status

static void status(Ed *e, int color, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->status, sizeof e->status, fmt, ap);
    va_end(ap);
    e->status_col = color;
    e->status_time = g_ticks;
}

static void update_title(Ed *e) {
    char t[64];
    const char *name = e->path[0] ? strrchr(e->path, '/') + 1 : "untitled";
    snprintf(t, sizeof t, "Edit - %s%s", name, e->dirty ? " *" : "");
    if (strcmp(t, e->win->title)) win_set_title(e->win, t);
    char tab[16];
    snprintf(tab, sizeof tab, "%.12s%s", name, e->dirty ? "*" : "");
    if (strcmp(tab, e->win->tab_name)) {
        strlcpy(e->win->tab_name, tab, sizeof e->win->tab_name);
        wm_dirty();
    }
}

static bool save(Ed *e) {
    if (!e->path[0]) {
        e->mode = 3;
        e->input_len = 0;
        e->input[0] = 0;
        return false;
    }
    int len;
    char *s = get_text(e, &len);
    bool ok = fs_write("/", e->path, s, (u32)len) != NULL;
    kfree(s);
    if (ok) {
        e->dirty = false;
        status(e, C_LTGREEN, "saved %s", e->path);
    } else {
        status(e, C_LTRED, "could not save %s", e->path);
    }
    return ok;
}

static void run_file(Ed *e) {
    if (!save(e)) return;
    int len;
    char *s = get_text(e, &len);
    char err[300];
    int line = 0;
    bool ok = clay_check(s, e->path, err, sizeof err, &line);
    kfree(s);
    if (!ok) {
        const char *m = err;
        const char *c = strstr(err, ": ");
        if (c) m = c + 2;
        // skip "line:col:" if it is still there
        status(e, C_LTRED, "line %d: %s", line, m);
        if (line > 0 && line <= e->n) {
            e->cy = line - 1;
            e->cx = 0;
            e->sel = false;
        }
        return;
    }
    run_program(e->path, NULL, NULL);
    status(e, C_LTGREEN, "running %s", strrchr(e->path, '/') + 1);
}

// ------------------------------------------------------------------ drawing

enum { HL_TEXT, HL_KEY, HL_TYPE, HL_FUNC, HL_CONST, HL_NUM, HL_STR, HL_COMMENT, HL_PRE };
static const u8 hl_color[] = { C_BLUE, C_PURPLE, C_CYAN, C_RED, C_RED, C_ORANGE, C_GREEN, C_DKGRAY, C_PINK };

// colors one line; returns whether a block comment is still open at its end
static bool highlight(const Line *l, bool in_comment, u8 *out) {
    int i = 0, n = l->len;
    const char *s = l->s;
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
            if (pre && (k == 1 || k == 0) && st > 0 && s[st - 1] == '#') h = HL_PRE;
            for (int j = st; j < i; j++) out[j] = h;
            continue;
        }
        out[i++] = (pre && c == '#') ? HL_PRE : HL_TEXT;
    }
    return in_comment;
}

static int text_cols(Ed *e) { return MAX(4, e->win->w / CW - GUTTER); }
static int text_rows(Ed *e) { return MAX(2, (e->win->h - CH - 2) / CH); }

static void scroll_to_cursor(Ed *e) {
    int rows = text_rows(e), cols = text_cols(e);
    if (e->cy < e->top) e->top = e->cy;
    if (e->cy >= e->top + rows) e->top = e->cy - rows + 1;
    if (e->cx < e->left) e->left = e->cx;
    if (e->cx >= e->left + cols) e->left = e->cx - cols + 1;
}

static void render(Ed *e) {
    Canvas *c = &e->win->canvas;
    int rows = text_rows(e), cols = text_cols(e);
    g_clear(c, C_WHITE);
    g_rect(c, 0, 0, GUTTER * CW - 4, c->h, GRAY(20));
    int y0 = 0, x0 = 0, y1 = 0, x1 = 0;
    bool sel = has_sel(e);
    if (sel) sel_range(e, &y0, &x0, &y1, &x1);
    // block comment state up to the first visible line
    bool inc = false;
    static u8 hl[4096];
    if (e->clay)
        for (int y = 0; y < e->top && y < e->n; y++) {
            if (e->lines[y].len > (int)sizeof hl) continue;
            inc = highlight(&e->lines[y], inc, hl);
        }
    for (int r = 0; r < rows; r++) {
        int y = e->top + r;
        int py = r * CH + 1;
        if (y >= e->n) break;
        Line *l = &e->lines[y];
        if (y == e->cy) g_rect(c, GUTTER * CW - 4, py - 1, c->w, CH, GRAY(22));
        char num[12];
        snprintf(num, sizeof num, "%4d", y + 1);
        g_text(c, 0, py, num + (strlen(num) > 4 ? strlen(num) - 4 : 0), y == e->cy ? C_RED : C_DKGRAY, -1);
        int len = MIN(l->len, (int)sizeof hl);
        if (e->clay) inc = highlight(l, inc, hl);
        else memset(hl, HL_TEXT, len);
        for (int k = 0; k < cols; k++) {
            int x = e->left + k;
            int px = (GUTTER + k) * CW - 2;
            bool in_sel = sel && (y > y0 || (y == y0 && x >= x0)) && (y < y1 || (y == y1 && x < x1));
            if (in_sel) g_rect(c, px, py - 1, CW, CH, C_BLUE);
            if (x >= len) {
                if (in_sel && x == len && y < y1) g_rect(c, px, py - 1, CW, CH, C_BLUE);
                break;
            }
            char ch = l->s[x];
            if (ch != ' ') g_char(c, px, py, (u8)ch, in_sel ? C_WHITE : hl_color[hl[x]], -1);
        }
    }
    // cursor
    if (e->mode == 0) {
        int px = (GUTTER + e->cx - e->left) * CW - 2, py = (e->cy - e->top) * CH;
        if (e->cy >= e->top && e->cy < e->top + rows && e->cx >= e->left) g_rect(c, px, py - 1, 2, CH, C_BLACK);
    }
    // status bar
    int sy = c->h - CH - 1;
    g_rect(c, 0, sy, c->w, CH + 1, C_BLUE);
    char right[48];
    snprintf(right, sizeof right, "%d:%d ", e->cy + 1, e->cx + 1);
    if (e->mode) {
        const char *label = e->mode == 1 ? "Find: " : e->mode == 2 ? "Go to line: " : "Save as: ";
        int x = g_text(c, 3, sy + 1, label, C_YELLOW, -1);
        x = g_text(c, x, sy + 1, e->input, C_WHITE, -1);
        g_rect(c, x, sy + 1, 2, CH - 1, C_WHITE);
    } else if (e->status[0] && g_ticks - e->status_time < 6000) {
        g_rect(c, 0, sy, c->w, CH + 1, e->status_col == C_LTRED ? C_RED : C_GREEN);
        g_textn(c, 3, sy + 1, e->status, (c->w - 80) / CW, C_WHITE, -1);
    } else {
        g_text(c, 3, sy + 1, "^S save F5 run ^F find ^Z undo ^T tab ^Q close", C_LTCYAN, -1);
    }
    g_text(c, c->w - (int)strlen(right) * CW, sy + 1, right, C_YELLOW, -1);
}

// ------------------------------------------------------------------ editing commands

static void clamp_cursor(Ed *e) {
    e->cy = CLAMP(e->cy, 0, e->n - 1);
    e->cx = CLAMP(e->cx, 0, e->lines[e->cy].len);
}

static int indent_of(Line *l) {
    int i = 0;
    while (i < l->len && l->s[i] == ' ') i++;
    return i;
}

static void newline(Ed *e) {
    checkpoint(e, 0);
    if (has_sel(e)) delete_sel(e);
    Line *l = &e->lines[e->cy];
    int ind = indent_of(l);
    if (ind > e->cx) ind = e->cx;
    bool opens = e->cx > 0 && l->s[e->cx - 1] == '{';
    insert_text(e, "\n", 1);
    char sp[64];
    int add = ind + (opens ? 4 : 0);
    add = MIN(add, 60);
    memset(sp, ' ', add);
    insert_text(e, sp, add);
    // "{|}" -> put the brace on its own line
    Line *nl = &e->lines[e->cy];
    if (opens && e->cx < nl->len && nl->s[e->cx] == '}') {
        int keep = e->cx;
        int cy = e->cy;
        insert_text(e, "\n", 1);
        memset(sp, ' ', ind);
        insert_text(e, sp, ind);
        e->cy = cy;
        e->cx = keep;
    }
}

static void type_char(Ed *e, char ch) {
    checkpoint(e, 1);
    if (has_sel(e)) delete_sel(e);
    Line *l = &e->lines[e->cy];
    // typing '}' on a blank line dedents
    if (ch == '}' && indent_of(l) == l->len && l->len >= 4 && e->cx == l->len) {
        l->len -= 4;
        e->cx -= 4;
    }
    // typing a closer that is already there just steps over it
    if ((ch == ')' || ch == ']' || ch == '"') && e->cx < l->len && l->s[e->cx] == ch) {
        e->cx++;
        return;
    }
    insert_text(e, &ch, 1);
    // auto-close brackets and quotes when nothing follows
    l = &e->lines[e->cy];
    char close = ch == '(' ? ')' : ch == '[' ? ']' : ch == '"' ? '"' : 0;
    if (close && (e->cx == l->len || l->s[e->cx] == ' ' || l->s[e->cx] == ')')) {
        insert_text(e, &close, 1);
        e->cx--;
    }
}

static void backspace(Ed *e) {
    if (has_sel(e)) { checkpoint(e, 0); delete_sel(e); return; }
    if (e->cx == 0 && e->cy == 0) return;
    checkpoint(e, 2);
    if (e->cx == 0) {
        Line *prev = &e->lines[e->cy - 1], *l = &e->lines[e->cy];
        int px = prev->len;
        line_reserve(prev, prev->len + l->len);
        memcpy(prev->s + prev->len, l->s, l->len);
        prev->len += l->len;
        delete_line(e, e->cy);
        e->cy--;
        e->cx = px;
        return;
    }
    Line *l = &e->lines[e->cy];
    int del = 1;
    if (indent_of(l) >= e->cx && e->cx % 4 == 0 && e->cx >= 4) del = 4;     // remove one indent level
    else if (e->cx < l->len) {
        char a = l->s[e->cx - 1], b = l->s[e->cx];
        if ((a == '(' && b == ')') || (a == '[' && b == ']') || (a == '{' && b == '}') || (a == '"' && b == '"')) {
            memmove(l->s + e->cx, l->s + e->cx + 1, l->len - e->cx - 1);
            l->len--;
        }
    }
    memmove(l->s + e->cx - del, l->s + e->cx, l->len - e->cx);
    l->len -= del;
    e->cx -= del;
}

static void delete_fwd(Ed *e) {
    if (has_sel(e)) { checkpoint(e, 0); delete_sel(e); return; }
    Line *l = &e->lines[e->cy];
    if (e->cx == l->len) {
        if (e->cy + 1 >= e->n) return;
        checkpoint(e, 2);
        Line *nx = &e->lines[e->cy + 1];
        line_reserve(l, l->len + nx->len);
        memcpy(l->s + l->len, nx->s, nx->len);
        l->len += nx->len;
        delete_line(e, e->cy + 1);
        return;
    }
    checkpoint(e, 2);
    memmove(l->s + e->cx, l->s + e->cx + 1, l->len - e->cx - 1);
    l->len--;
}

static void copy(Ed *e, bool cut) {
    kfree(clipboard);
    if (has_sel(e)) {
        clipboard = sel_text(e, &clip_len);
        if (cut) { checkpoint(e, 0); delete_sel(e); }
    } else {
        // whole line
        Line *l = &e->lines[e->cy];
        clipboard = kmalloc_sys(l->len + 2);
        memcpy(clipboard, l->s, l->len);
        clipboard[l->len] = '\n';
        clip_len = l->len + 1;
        clipboard[clip_len] = 0;
        if (cut) {
            checkpoint(e, 0);
            if (e->n > 1) delete_line(e, e->cy);
            else e->lines[0].len = 0;
            clamp_cursor(e);
            e->cx = 0;
        }
    }
    status(e, C_LTGREEN, cut ? "cut" : "copied");
}

static void paste(Ed *e) {
    if (!clipboard) return;
    checkpoint(e, 0);
    if (has_sel(e)) delete_sel(e);
    bool whole_line = clip_len && clipboard[clip_len - 1] == '\n' && !strchr(clipboard, '\n')[1];
    if (whole_line) e->cx = 0;
    insert_text(e, clipboard, clip_len);
}

static void toggle_comment(Ed *e) {
    checkpoint(e, 0);
    int a = e->cy, b = e->cy;
    if (has_sel(e)) {
        int x0, x1;
        sel_range(e, &a, &x0, &b, &x1);
        if (x1 == 0 && b > a) b--;
    }
    bool all = true;
    for (int y = a; y <= b; y++) {
        Line *l = &e->lines[y];
        int i = indent_of(l);
        if (i < l->len && !(i + 1 < l->len && l->s[i] == '/' && l->s[i + 1] == '/')) all = false;
    }
    for (int y = a; y <= b; y++) {
        Line *l = &e->lines[y];
        int i = indent_of(l);
        if (i >= l->len) continue;
        if (all) {
            int d = (i + 2 < l->len && l->s[i + 2] == ' ') ? 3 : 2;
            memmove(l->s + i, l->s + i + d, l->len - i - d);
            l->len -= d;
            if (y == e->cy) e->cx = MAX(i, e->cx - d);
        } else {
            line_reserve(l, l->len + 3);
            memmove(l->s + i + 3, l->s + i, l->len - i);
            memcpy(l->s + i, "// ", 3);
            l->len += 3;
            if (y == e->cy) e->cx += 3;
        }
    }
}

static void find_next(Ed *e, bool from_start) {
    if (!e->find[0]) return;
    int fl = (int)strlen(e->find);
    int y = e->cy, x = from_start ? e->cx : e->cx + 1;
    for (int k = 0; k <= e->n; k++) {
        Line *l = &e->lines[y];
        for (int i = x; i + fl <= l->len; i++)
            if (!strncasecmp(l->s + i, e->find, fl)) {
                e->cy = y;
                e->sy = y;
                e->sx = i;
                e->cx = i + fl;
                e->sel = true;
                return;
            }
        y = (y + 1) % e->n;
        x = 0;
    }
    status(e, C_LTRED, "not found: %s", e->find);
}

static void prompt_key(Ed *e, Event *ev) {
    int k = ev->key;
    if (k == KEY_ESC) { e->mode = 0; return; }
    if (k == KEY_BKSP) { if (e->input_len) e->input[--e->input_len] = 0; return; }
    if (k == KEY_ENTER) {
        int mode = e->mode;
        e->mode = 0;
        if (mode == 1) {
            strlcpy(e->find, e->input, sizeof e->find);
            find_next(e, true);
        } else if (mode == 2) {
            int line = (int)strtoll(e->input, NULL, 10);
            if (line > 0) { e->cy = MIN(line, e->n) - 1; e->cx = 0; e->sel = false; }
        } else if (mode == 3 && e->input_len) {
            char p[256];
            fs_abspath("/Home", e->input, p, sizeof p);
            if (!strchr(e->input, '.')) strlcat(p, ".cl", sizeof p);
            strlcpy(e->path, p, sizeof e->path);
            e->clay = str_ends_with(e->path, ".cl");
            save(e);
        }
        return;
    }
    if (k >= 32 && k < 127 && e->input_len < (int)sizeof e->input - 1) {
        e->input[e->input_len++] = (char)k;
        e->input[e->input_len] = 0;
    }
}

static void move(Ed *e, int k, bool ctrl, bool shift) {
    if (shift && !e->sel) { e->sel = true; e->sx = e->cx; e->sy = e->cy; }
    if (!shift && has_sel(e) && (k == KEY_LEFT || k == KEY_RIGHT)) {
        int y0, x0, y1, x1;
        sel_range(e, &y0, &x0, &y1, &x1);
        if (k == KEY_LEFT) { e->cy = y0; e->cx = x0; } else { e->cy = y1; e->cx = x1; }
        e->sel = false;
        return;
    }
    if (!shift) e->sel = false;
    Line *l = &e->lines[e->cy];
    int rows = text_rows(e);
    switch (k) {
    case KEY_LEFT:
        if (ctrl) {
            while (e->cx > 0 && !isalnum(l->s[e->cx - 1])) e->cx--;
            while (e->cx > 0 && isalnum(l->s[e->cx - 1])) e->cx--;
        } else if (e->cx > 0) e->cx--;
        else if (e->cy > 0) { e->cy--; e->cx = e->lines[e->cy].len; }
        e->want_x = e->cx;
        return;
    case KEY_RIGHT:
        if (ctrl) {
            while (e->cx < l->len && !isalnum(l->s[e->cx])) e->cx++;
            while (e->cx < l->len && isalnum(l->s[e->cx])) e->cx++;
        } else if (e->cx < l->len) e->cx++;
        else if (e->cy + 1 < e->n) { e->cy++; e->cx = 0; }
        e->want_x = e->cx;
        return;
    case KEY_UP: e->cy--; break;
    case KEY_DOWN: e->cy++; break;
    case KEY_PGUP: e->cy -= rows - 1; e->top -= rows - 1; if (e->top < 0) e->top = 0; break;
    case KEY_PGDN: e->cy += rows - 1; e->top += rows - 1; break;
    case KEY_HOME:
        if (ctrl) { e->cy = 0; e->cx = 0; }
        else { int i = indent_of(l); e->cx = e->cx == i ? 0 : i; }
        e->want_x = e->cx;
        return;
    case KEY_END:
        if (ctrl) e->cy = e->n - 1;
        e->cx = e->lines[CLAMP(e->cy, 0, e->n - 1)].len;
        e->want_x = e->cx;
        clamp_cursor(e);
        return;
    }
    e->cy = CLAMP(e->cy, 0, e->n - 1);
    e->cx = MIN(e->want_x, e->lines[e->cy].len);
}

static bool handle_key(Ed *e, Event *ev) {
    int k = ev->key;
    bool ctrl = ev->mods & MOD_CTRL, shift = ev->mods & MOD_SHIFT;
    if (e->mode) { prompt_key(e, ev); return true; }
    if (k != 'q' || !ctrl) e->quit_armed = false;
    if (ctrl) {
        switch (tolower(k)) {
        case 's': save(e); return true;
        case 'q':
            if (e->dirty && !e->quit_armed) {
                e->quit_armed = true;
                status(e, C_LTRED, "unsaved changes - Ctrl+Q again to close anyway, Ctrl+S to save");
                return true;
            }
            return false;
        case 'z': undo(e, false); return true;
        case 'y': undo(e, true); return true;
        case 'c': copy(e, false); return true;
        case 'x': copy(e, true); return true;
        case 'v': paste(e); return true;
        case 'a':
            e->sel = true; e->sy = 0; e->sx = 0;
            e->cy = e->n - 1; e->cx = e->lines[e->cy].len;
            return true;
        case 'f':
            e->mode = 1;
            strlcpy(e->input, e->find, sizeof e->input);
            if (has_sel(e)) {
                int l;
                char *s = sel_text(e, &l);
                if (!strchr(s, '\n')) strlcpy(e->input, s, sizeof e->input);
                kfree(s);
            }
            e->input_len = (int)strlen(e->input);
            return true;
        case 'g': e->mode = 2; e->input_len = 0; e->input[0] = 0; return true;
        case 't': edit_open_tab(NULL, e->win); return true;
        case 'd': {
            checkpoint(e, 0);
            Line *l = &e->lines[e->cy];
            insert_line(e, e->cy + 1, l->s, l->len);
            e->cy++;
            return true;
        }
        case '/': toggle_comment(e); return true;
        }
    }
    switch (k) {
    case KEY_F5: run_file(e); return true;
    case KEY_F3: find_next(e, false); return true;
    case KEY_ENTER: newline(e); return true;
    case KEY_BKSP: backspace(e); return true;
    case KEY_DEL: delete_fwd(e); return true;
    case KEY_TAB:
        checkpoint(e, 0);
        if (has_sel(e)) {
            int y0, x0, y1, x1;
            sel_range(e, &y0, &x0, &y1, &x1);
            if (x1 == 0 && y1 > y0) y1--;
            for (int y = y0; y <= y1; y++) {
                Line *l = &e->lines[y];
                if (shift) {
                    int d = MIN(4, indent_of(l));
                    memmove(l->s, l->s + d, l->len - d);
                    l->len -= d;
                } else {
                    line_reserve(l, l->len + 4);
                    memmove(l->s + 4, l->s, l->len);
                    memset(l->s, ' ', 4);
                    l->len += 4;
                }
            }
            clamp_cursor(e);
            return true;
        }
        if (shift) {
            Line *l = &e->lines[e->cy];
            int d = MIN(4, indent_of(l));
            memmove(l->s, l->s + d, l->len - d);
            l->len -= d;
            e->cx = MAX(0, e->cx - d);
            return true;
        }
        insert_text(e, "    ", 4 - e->cx % 4);
        return true;
    case KEY_UP: case KEY_DOWN: case KEY_LEFT: case KEY_RIGHT:
    case KEY_HOME: case KEY_END: case KEY_PGUP: case KEY_PGDN:
        move(e, k, ctrl, shift);
        e->last_op = 0;
        return true;
    case KEY_ESC:
        e->sel = false;
        return true;
    }
    if (k >= 32 && k < 256 && !ctrl && !(ev->mods & MOD_ALT)) type_char(e, (char)k);
    return true;
}

static void mouse_to_pos(Ed *e, int mx, int my, int *x, int *y) {
    int r = my / CH;
    *y = CLAMP(e->top + r, 0, e->n - 1);
    int c = (mx + 2 - GUTTER * CW + CW / 2) / CW;
    *x = CLAMP(e->left + c, 0, e->lines[*y].len);
}

static void select_word(Ed *e) {
    Line *l = &e->lines[e->cy];
    int a = e->cx, b = e->cx;
    while (a > 0 && (isalnum(l->s[a - 1]) || l->s[a - 1] == '_')) a--;
    while (b < l->len && (isalnum(l->s[b]) || l->s[b] == '_')) b++;
    e->sel = true;
    e->sy = e->cy;
    e->sx = a;
    e->cx = b;
}

typedef struct {
    char path[256];
    Window *join;
} EditArgs;

static void edit_task(void *arg) {
    Ed *e = kcalloc(sizeof *e);
    EditArgs a = *(EditArgs *)arg;
    kfree(arg);
    strlcpy(e->path, a.path, sizeof e->path);
    e->win = win_create(g_cur, "Edit", -1, -1, 72 * CW, 44 * CH, WF_RESIZABLE | WF_CLOSE_EV);
    if (!e->win) return;
    strlcpy(e->win->tab_name, "untitled", sizeof e->win->tab_name);
    if (a.join && win_valid(a.join)) win_tab_join(a.join, e->win);
    else win_focus(e->win);
    FsNode *f = e->path[0] ? fs_lookup("/", e->path) : NULL;
    if (f && !f->dir) set_text(e, (const char *)f->data, (int)f->size);
    else {
        set_text(e, "", 0);
        if (e->path[0]) status(e, C_LTGREEN, "new file: %s", e->path);
    }
    e->clay = !e->path[0] || str_ends_with(e->path, ".cl");
    bool redraw = true;
    for (;;) {
        Event ev;
        bool any = false;
        while (win_poll(e->win, &ev)) {
            any = true;
            switch (ev.type) {
            case EV_KEY:
                if (!handle_key(e, &ev)) task_exit();
                clamp_cursor(e);
                scroll_to_cursor(e);
                break;
            case EV_CLOSE:
                if (e->dirty && !e->quit_armed) {
                    e->quit_armed = true;
                    status(e, C_LTRED, "unsaved changes - close again to discard, Ctrl+S to save");
                } else {
                    task_exit();
                }
                break;
            case EV_MDOWN:
                if (ev.key == 1 && ev.y < e->win->h - CH - 1) {
                    int x, y;
                    mouse_to_pos(e, ev.x, ev.y, &x, &y);
                    bool dbl = g_ticks - e->last_click < 400 && y == e->cy && abs_i(x - e->cx) < 2;
                    e->last_click = g_ticks;
                    e->cy = y;
                    e->cx = x;
                    e->want_x = x;
                    if (dbl) { select_word(e); e->dragging = false; break; }
                    if (ev.mods & MOD_SHIFT) {
                        if (!e->sel) { e->sel = true; }
                    } else {
                        e->sel = true;
                        e->sx = x;
                        e->sy = y;
                    }
                    e->dragging = true;
                    e->mode = 0;
                }
                break;
            case EV_MMOVE:
                if (e->dragging && (g_mouse_btn & 1)) {
                    int x, y;
                    if (ev.y < 0 && e->top > 0) e->top--;
                    if (ev.y >= e->win->h - CH && e->top + text_rows(e) < e->n) e->top++;
                    mouse_to_pos(e, ev.x, CLAMP(ev.y, 0, e->win->h - CH - 2), &x, &y);
                    e->cx = x;
                    e->cy = y;
                    e->want_x = x;
                }
                break;
            case EV_MUP:
                e->dragging = false;
                break;
            case EV_WHEEL:
                e->top = CLAMP(e->top - ev.wheel * 3, 0, MAX(0, e->n - 1));
                break;
            case EV_RESIZE:
                scroll_to_cursor(e);
                break;
            }
        }
        if (any || redraw) {
            update_title(e);
            render(e);
            redraw = false;
        }
        if (e->status[0] && g_ticks - e->status_time >= 6000 && g_ticks - e->status_time < 6100) redraw = true;
        task_sleep(any ? 10 : 100);
    }
}

void edit_open_tab(const char *path, Window *join) {
    EditArgs *a = kcalloc_sys(sizeof *a);
    if (path) strlcpy(a->path, path, sizeof a->path);
    a->join = join;
    Task *t = task_create("Edit", edit_task, a, NULL, 256 * 1024);
    if (t) heap_set_owner(a, t->id);
}

// opens as a new tab of the editor on this desktop tab, if there is one
void edit_open(const char *path) {
    edit_open_tab(path, win_find_named("Edit"));
}

void edit_open_new_window(const char *path) {
    edit_open_tab(path, NULL);
}
