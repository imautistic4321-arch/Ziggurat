// viewer.c - a read-only text viewer with word wrap. A word that would touch
// the border moves down to the next line; indented lines keep their indent.
#include "kernel.h"

#define CW 8
#define CH 8

// Splits one logical line into display rows. Returns the number of rows.
int wrap_text(const char *s, int n, int cols, int *starts, int *lens, int max) {
    if (cols < 4) cols = 4;
    int indent = 0;
    while (indent < n && s[indent] == ' ') indent++;
    if (indent > cols / 2) indent = 0;
    int rows = 0, pos = 0;
    if (n == 0) {
        if (max > 0) { starts[0] = 0; lens[0] = 0; }
        return 1;
    }
    while (pos < n && rows < max) {
        int width = rows == 0 ? cols : cols - indent;
        int left = n - pos;
        if (left <= width) {
            starts[rows] = pos;
            lens[rows++] = left;
            break;
        }
        // last space that keeps the row inside the border
        int cut = -1;
        for (int i = width; i > 0; i--)
            if (s[pos + i] == ' ') { cut = i; break; }
        if (cut <= 0) cut = width;              // one long word: break it
        starts[rows] = pos;
        lens[rows++] = cut;
        pos += cut;
        while (pos < n && s[pos] == ' ') pos++;
    }
    return rows;
}

typedef struct {
    int off, len;       // into the text
    u8 indent;
    u8 color;
} Row;

typedef struct {
    Window *win;
    char path[256];
    char *text;
    int size;
    Row *rows;
    int nrows, cap;
    int top;
    int cols;
} View;

static void add_row(View *v, int off, int len, int indent, int color) {
    if (v->nrows == v->cap) {
        int nc = v->cap ? v->cap * 2 : 256;
        Row *nr = kmalloc(sizeof(Row) * nc);
        if (v->rows) memcpy(nr, v->rows, sizeof(Row) * v->nrows);
        kfree(v->rows);
        v->rows = nr;
        v->cap = nc;
    }
    Row *r = &v->rows[v->nrows++];
    r->off = off;
    r->len = len;
    r->indent = (u8)indent;
    r->color = (u8)color;
}

static bool is_rule(const char *s, int n) {
    if (n < 3) return false;
    for (int i = 0; i < n; i++) if (s[i] != '-' && s[i] != '=') return false;
    return true;
}

static void reflow(View *v) {
    v->cols = MAX(8, (v->win->w - 8) / CW);
    v->nrows = 0;
    const char *t = v->text;
    int p = 0;
    static int st[512], ln[512];
    while (p <= v->size) {
        int e = p;
        while (e < v->size && t[e] != '\n') e++;
        int n = e - p;
        if (n && t[p + n - 1] == '\r') n--;
        // headings: a line followed by ---- or ====, or a line in capitals
        int color = C_BLUE;
        int ne = e + 1;
        while (ne < v->size && t[ne] != '\n') ne++;
        if (e < v->size && is_rule(t + e + 1, ne - e - 1)) color = C_RED;
        if (is_rule(t + p, n)) color = C_PURPLE;
        if (n > 0 && t[p] == ' ' && t[p + 1] == ' ') color = color == C_BLUE ? C_BLACK : color;
        int indent = 0;
        while (indent < n && t[p + indent] == ' ') indent++;
        if (indent > v->cols / 2) indent = 0;
        int rows = wrap_text(t + p, n, v->cols, st, ln, 512);
        for (int i = 0; i < rows; i++) add_row(v, p + st[i], ln[i], i ? indent : 0, color);
        if (e >= v->size) break;
        p = e + 1;
    }
}

static int visible(View *v) { return MAX(1, (v->win->h - 12) / CH); }

static void render(View *v) {
    Canvas *c = &v->win->canvas;
    g_clear(c, C_WHITE);
    int vis = visible(v);
    for (int i = 0; i < vis && v->top + i < v->nrows; i++) {
        Row *r = &v->rows[v->top + i];
        g_textn(c, 4 + r->indent * CW, 2 + i * CH, v->text + r->off, r->len, r->color, -1);
    }
    int sy = c->h - 10;
    g_rect(c, 0, sy, c->w, 10, C_BLUE);
    char st[96];
    int pct = v->nrows > vis ? (v->top + vis) * 100 / v->nrows : 100;
    snprintf(st, sizeof st, " %s  %d%%   arrows/PgUp/PgDn/wheel scroll  E edit  Esc close",
             strrchr(v->path, '/') ? strrchr(v->path, '/') + 1 : v->path, MIN(pct, 100));
    g_textn(c, 0, sy + 1, st, c->w / CW, C_WHITE, -1);
}

static void viewer_task(void *arg) {
    View *v = kcalloc(sizeof *v);
    strlcpy(v->path, arg, sizeof v->path);
    kfree(arg);
    FsNode *f = fs_lookup("/", v->path);
    if (!f || f->dir) return;
    v->size = (int)f->size;
    v->text = kmalloc(v->size + 1);
    memcpy(v->text, f->data, v->size);
    v->text[v->size] = 0;
    const char *name = strrchr(v->path, '/') ? strrchr(v->path, '/') + 1 : v->path;
    v->win = win_create(g_cur, "View", -1, -1, 600, 400, WF_RESIZABLE | WF_CLOSE_EV);
    if (!v->win) return;
    char title[80];
    snprintf(title, sizeof title, "View - %s", name);
    win_set_title(v->win, title);
    strlcpy(v->win->tab_name, name, sizeof v->win->tab_name);
    win_focus(v->win);
    reflow(v);
    render(v);
    for (;;) {
        Event e;
        bool any = false;
        while (win_poll(v->win, &e)) {
            any = true;
            int vis = visible(v), maxtop = MAX(0, v->nrows - vis);
            switch (e.type) {
            case EV_CLOSE: return;
            case EV_RESIZE: reflow(v); break;
            case EV_WHEEL: v->top -= e.wheel * 3; break;
            case EV_KEY:
                switch (e.key) {
                case KEY_ESC: case 'q': return;
                case KEY_UP: v->top--; break;
                case KEY_DOWN: case KEY_ENTER: v->top++; break;
                case KEY_PGUP: v->top -= vis - 1; break;
                case KEY_PGDN: case ' ': v->top += vis - 1; break;
                case KEY_HOME: v->top = 0; break;
                case KEY_END: v->top = maxtop; break;
                case 'e': case 'E': edit_open(v->path); break;
                }
                break;
            }
            v->top = CLAMP(v->top, 0, maxtop);
        }
        if (any) render(v);
        task_sleep(any ? 10 : 100);
    }
}

void viewer_open(const char *path) {
    char *arg = kmalloc_sys(256);
    strlcpy(arg, path, 256);
    Task *t = task_create("View", viewer_task, arg, NULL, 128 * 1024);
    if (t) heap_set_owner(arg, t->id);
}
