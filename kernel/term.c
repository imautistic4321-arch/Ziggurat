// term.c - text terminals drawn into windows: scrollback, colors, line
// editing with history and Tab completion, and printing for tasks.
#include "kernel.h"

#define CW 8
#define CH 8
#define PAD 2

bool (*term_complete)(Term *t, char *buf, usize cap, int *len, int *pos);
void (*term_on_ctrl_t)(Term *t);

static Cell *line_at(Term *t, int i) {
    return t->buf + ((t->top + i) % TERM_LINES) * TERM_MAXCOLS;
}

static void clear_line(Term *t, Cell *l) {
    for (int i = 0; i < TERM_MAXCOLS; i++) {
        l[i].ch = ' ';
        l[i].fg = t->fg;
        l[i].bg = t->bg;
    }
}

Term *term_create(Window *w) {
    Term *t = kcalloc_sys(sizeof *t);
    t->buf = kmalloc_sys(sizeof(Cell) * TERM_LINES * TERM_MAXCOLS);
    t->history = kcalloc_sys(sizeof(char *) * 64);
    t->win = w;
    t->fg = C_BLUE;
    t->bg = C_WHITE;
    t->nlines = 1;
    t->cursor_on = true;
    t->prompt_fg = -1;
    clear_line(t, line_at(t, 0));
    w->term = t;
    w->flags |= WF_TERMINAL;
    term_resized(t);
    return t;
}

// a terminal with no window: what programs print is collected in t->cap, and
// readline takes its lines from t->feed. Kiln runs lesson code against one.
Term *term_capture_new(u32 size) {
    Term *t = kcalloc_sys(sizeof *t);
    t->cap = kmalloc_sys(size);
    t->cap_size = size;
    t->cols = 40;
    t->rows = 25;
    t->fg = C_BLUE;
    t->bg = C_WHITE;
    t->nlines = 1;
    t->prompt_fg = -1;
    t->cap[0] = 0;
    return t;
}

void term_capture_reset(Term *t, const char *feed) {
    t->cap_len = 0;
    t->cap[0] = 0;
    t->feed = feed;
    t->fg = C_BLUE;
    t->bg = C_WHITE;
}

static void cap_add(Term *t, const char *s, usize n) {
    for (usize i = 0; i < n && t->cap_len + 1 < t->cap_size; i++) t->cap[t->cap_len++] = s[i];
    t->cap[t->cap_len] = 0;
}

static void drop_images(Term *t, bool all) {
    int k = 0;
    for (int i = 0; i < t->nimg; i++) {
        TermImg *im = &t->imgs[i];
        u64 end = im->line + (u64)((im->h + CH - 1) / CH);
        if (all || end <= t->base) kfree(im->px);
        else t->imgs[k++] = *im;
    }
    t->nimg = k;
}

// a picture printed into the terminal: it takes up whole lines and scrolls with the text
void term_image(Term *t, const u8 *px, int w, int h) {
    if (!t || t->cap || w <= 0 || h <= 0) return;
    if (!t->imgs) t->imgs = kcalloc_sys(sizeof(TermImg) * TERM_MAXIMG);
    drop_images(t, false);
    if (t->nimg == TERM_MAXIMG) {                  // forget the oldest
        kfree(t->imgs[0].px);
        memmove(t->imgs, t->imgs + 1, sizeof(TermImg) * (TERM_MAXIMG - 1));
        t->nimg--;
    }
    if (t->cx) term_write(t, "\n", 1);
    TermImg *im = &t->imgs[t->nimg++];
    im->px = kmalloc_sys((usize)w * h);
    memcpy(im->px, px, (usize)w * h);
    im->w = w;
    im->h = h;
    im->line = t->base + (u64)t->cy;
    int rows = (h + CH - 1) / CH;
    for (int i = 0; i < rows; i++) term_write(t, "\n", 1);
}

void term_free(Term *t) {
    if (!t) return;
    if (t->imgs) { drop_images(t, true); kfree(t->imgs); t->imgs = NULL; }
    for (int i = 0; i < t->hist_n; i++) kfree(t->history[i]);
    kfree(t->history);
    kfree(t->buf);
    if (t->win && t->win->term == t) t->win->term = NULL;
    kfree(t);
}

void term_resized(Term *t) {
    t->cols = CLAMP((t->win->w - PAD * 2) / CW, 8, TERM_MAXCOLS);
    t->rows = MAX(2, (t->win->h - PAD * 2) / CH);
    t->dirty = true;
}

void term_color(Term *t, int fg, int bg) {
    if (!t) return;
    if (fg >= 0) t->fg = fg;
    if (bg >= 0) t->bg = bg;
}

void term_clear(Term *t) {
    if (t->cap) { t->cap_len = 0; t->cap[0] = 0; return; }
    t->base += (u64)t->nlines;                     // the old lines are gone, and their pictures
    if (t->imgs) drop_images(t, true);
    t->nlines = 1;
    t->cx = 0;
    t->cy = 0;
    t->scroll = 0;
    clear_line(t, line_at(t, 0));
    t->dirty = true;
}

static void newline(Term *t) {
    t->cx = 0;
    t->cy++;
    if (t->cy >= t->nlines) {
        if (t->nlines == TERM_LINES) {
            t->top = (t->top + 1) % TERM_LINES;
            t->base++;
            t->cy--;
        } else {
            t->nlines++;
        }
        clear_line(t, line_at(t, t->cy));
    }
}

static void put(Term *t, u8 c) {
    if (c == '\n') { newline(t); return; }
    if (c == '\r') { t->cx = 0; return; }
    if (c == '\t') {
        do put(t, ' '); while (t->cx % 4);
        return;
    }
    if (c == '\b') { if (t->cx) t->cx--; return; }
    if (c < 32 && c != 0) return;
    if (t->cx >= t->cols) {
        // word wrap: a word that would cross the border moves down whole
        Cell *l = line_at(t, t->cy);
        int sp = -1;
        if (!t->char_wrap && c != ' ')
            for (int i = t->cols - 1; i > 0; i--)
                if (l[i].ch == ' ') { sp = i; break; }
        if (sp > 0 && sp < t->cols - 1) {
            Cell tmp[TERM_MAXCOLS];
            int n = t->cols - 1 - sp;
            memcpy(tmp, l + sp + 1, n * sizeof(Cell));
            for (int i = sp + 1; i < t->cols; i++) l[i].ch = ' ';
            newline(t);
            memcpy(line_at(t, t->cy), tmp, n * sizeof(Cell));
            t->cx = n;
        } else {
            newline(t);
            if (c == ' ' && !t->char_wrap) return;
        }
    }
    Cell *l = line_at(t, t->cy);
    l[t->cx].ch = c ? c : ' ';
    l[t->cx].fg = t->fg;
    l[t->cx].bg = t->bg;
    t->cx++;
}

void term_write(Term *t, const char *s, usize n) {
    if (!t) {
        serial_write(s, n);
        return;
    }
    if (t->cap) { cap_add(t, s, n); return; }
    for (usize i = 0; i < n; i++) put(t, (u8)s[i]);
    t->scroll = 0;
    t->dirty = true;
    if (t->win) t->win->canvas.dirty = true;
}

void term_puts(Term *t, const char *s) { term_write(t, s, strlen(s)); }

void term_printf(Term *t, const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    term_write(t, buf, MIN((usize)n, sizeof buf - 1));
}

void term_render(Term *t) {
    if (!t || !t->dirty || !t->win) return;
    t->dirty = false;
    Canvas *c = &t->win->canvas;
    g_clear(c, t->bg);
    int first = MAX(0, t->nlines - t->rows) - t->scroll;
    if (first < 0) first = 0;
    for (int r = 0; r < t->rows; r++) {
        int li = first + r;
        if (li >= t->nlines) break;
        Cell *l = line_at(t, li);
        for (int x = 0; x < t->cols; x++) {
            Cell *cell = &l[x];
            int px = PAD + x * CW, py = PAD + r * CH;
            if (cell->bg != t->bg) g_rect(c, px, py, CW, CH, cell->bg);
            if (cell->ch != ' ') g_char(c, px, py, cell->ch, cell->fg, -1);
        }
        if (li == t->cy && t->cursor_on && t->scroll == 0) {
            int px = PAD + MIN(t->cx, t->cols - 1) * CW, py = PAD + r * CH;
            g_rect(c, px, py, CW, CH, C_BLUE);
            g_char(c, px, py, line_at(t, li)[MIN(t->cx, t->cols - 1)].ch, C_YELLOW, -1);
        }
    }
    for (int i = 0; i < t->nimg; i++) {           // pictures, where their lines are on screen
        TermImg *im = &t->imgs[i];
        i64 rel = (i64)(im->line - t->base) - first;
        int py = PAD + (int)rel * CH;
        if (im->line < t->base || py >= c->h || py + im->h <= 0) continue;
        Canvas pic = { im->px, im->w, im->h, 0, 0, im->w, im->h, false };
        g_blit(c, PAD, py, &pic);
    }
    if (t->scroll) {
        char s[32];
        snprintf(s, sizeof s, " scrolled %d ", t->scroll);
        g_text(c, c->w - (int)strlen(s) * 8 - 2, 2, s, C_BLACK, C_YELLOW);
    }
}

void term_handle_scroll(Term *t, const Event *e) {
    int maxs = MAX(0, t->nlines - t->rows);
    if (e->type == EV_WHEEL) t->scroll -= e->wheel * 3;
    else if (e->type == EV_KEY && e->key == KEY_PGUP) t->scroll += t->rows - 1;
    else if (e->type == EV_KEY && e->key == KEY_PGDN) t->scroll -= t->rows - 1;
    t->scroll = CLAMP(t->scroll, 0, maxs);
    t->dirty = true;
}

// waits for the next event on the terminal's window
static bool wait_event(Term *t, Event *e) {
    for (;;) {
        if (!t->win) return false;
        if (win_poll(t->win, e)) return true;
        task_sleep(250);
    }
}

int term_getkey(Term *t) {
    Event e;
    while (wait_event(t, &e)) {
        if (e.type == EV_WHEEL) { term_handle_scroll(t, &e); continue; }
        if (e.type == EV_KEY) return e.key;
    }
    return 0;
}

// ------------------------------------------------------------------ line editing

typedef struct {
    Term *t;
    int line, col;          // where the input starts
    int extent;             // cells drawn last time
} Input;

static void input_draw(Input *in, const char *buf, int len, int pos) {
    Term *t = in->t;
    t->cy = in->line;
    t->cx = in->col;
    int before = t->top;
    t->char_wrap = true;           // the input line wraps by character so the cursor math holds
    for (int i = 0; i < len; i++) put(t, (u8)buf[i]);
    int drawn = len;
    // blank out what was there before
    int save_cy = t->cy, save_cx = t->cx;
    for (int i = drawn; i < in->extent; i++) put(t, ' ');
    t->char_wrap = false;
    t->cy = save_cy;
    t->cx = save_cx;
    if (t->top != before) {
        int lost = (t->top - before + TERM_LINES) % TERM_LINES;
        in->line -= lost;
    }
    in->extent = len;
    // place the cursor
    int abs = in->col + pos;
    t->cy = in->line + abs / t->cols;
    t->cx = abs % t->cols;
    while (t->cy >= t->nlines) {
        t->nlines++;
        clear_line(t, line_at(t, t->nlines - 1));
    }
    t->scroll = 0;
    t->dirty = true;
}

static void hist_add(Term *t, const char *s) {
    if (!*s) return;
    if (t->hist_n && !strcmp(t->history[t->hist_n - 1], s)) return;
    if (t->hist_n == 64) {
        kfree(t->history[0]);
        memmove(t->history, t->history + 1, sizeof(char *) * 63);
        t->hist_n--;
    }
    char *c = kmalloc_sys(strlen(s) + 1);
    strcpy(c, s);
    t->history[t->hist_n++] = c;
}

static void put_prompt(Term *t, const char *prompt) {
    if (!prompt) return;
    int fg = t->fg;
    if (t->prompt_fg >= 0) t->fg = t->prompt_fg;
    term_puts(t, prompt);
    t->fg = fg;
}

bool term_readline(Term *t, const char *prompt, char *buf, usize cap, bool history) {
    if (t->cap) {
        // a capture terminal answers with the next line of its feed, echoed like typing
        if (prompt) cap_add(t, prompt, strlen(prompt));
        buf[0] = 0;
        if (!t->feed || !*t->feed) return false;
        const char *e = t->feed;
        while (*e && *e != '\n') e++;
        usize n = MIN((usize)(e - t->feed), cap - 1);
        memcpy(buf, t->feed, n);
        buf[n] = 0;
        t->feed = *e ? e + 1 : e;
        cap_add(t, buf, n);
        cap_add(t, "\n", 1);
        return true;
    }
    put_prompt(t, prompt);
    Input in = { t, t->cy, t->cx, 0 };
    int len = 0, pos = 0, hpos = t->hist_n;
    char saved[512];
    saved[0] = 0;
    buf[0] = 0;
    input_draw(&in, buf, len, pos);
    for (;;) {
        Event e;
        if (!wait_event(t, &e)) return false;
        if (e.type == EV_WHEEL) { term_handle_scroll(t, &e); continue; }
        if (e.type != EV_KEY) continue;
        int k = e.key;
        bool ctrl = e.mods & MOD_CTRL;
        if (k == KEY_PGUP || k == KEY_PGDN) { term_handle_scroll(t, &e); continue; }
        if (ctrl && (k == 'c' || k == 'C')) {
            g_cur->brk = false;
            pos = len;
            input_draw(&in, buf, len, pos);
            term_puts(t, "^C\n");
            buf[0] = 0;
            return false;
        }
        if (ctrl && (k == 't' || k == 'T') && term_on_ctrl_t) {
            term_on_ctrl_t(t);
            continue;
        }
        if (ctrl && (k == 'l' || k == 'L')) {
            term_clear(t);
            put_prompt(t, prompt);
            in.line = t->cy;
            in.col = t->cx;
            in.extent = 0;
        } else if (k == KEY_ENTER) {
            pos = len;
            input_draw(&in, buf, len, pos);
            term_puts(t, "\n");
            buf[len] = 0;
            if (history) hist_add(t, buf);
            return true;
        } else if (k == KEY_BKSP) {
            if (pos > 0) {
                memmove(buf + pos - 1, buf + pos, len - pos);
                len--;
                pos--;
            }
        } else if (k == KEY_DEL) {
            if (pos < len) {
                memmove(buf + pos, buf + pos + 1, len - pos - 1);
                len--;
            }
        } else if (k == KEY_LEFT) {
            if (ctrl) { while (pos > 0 && buf[pos - 1] == ' ') pos--; while (pos > 0 && buf[pos - 1] != ' ') pos--; }
            else if (pos > 0) pos--;
        } else if (k == KEY_RIGHT) {
            if (ctrl) { while (pos < len && buf[pos] != ' ') pos++; while (pos < len && buf[pos] == ' ') pos++; }
            else if (pos < len) pos++;
        } else if (k == KEY_HOME || (ctrl && k == 'a')) {
            pos = 0;
        } else if (k == KEY_END || (ctrl && k == 'e')) {
            pos = len;
        } else if (ctrl && k == 'u') {
            memmove(buf, buf + pos, len - pos);
            len -= pos;
            pos = 0;
        } else if (ctrl && k == 'k') {
            len = pos;
        } else if (k == KEY_UP && history) {
            if (hpos > 0) {
                if (hpos == t->hist_n) { buf[len] = 0; strlcpy(saved, buf, sizeof saved); }
                hpos--;
                len = (int)strlcpy(buf, t->history[hpos], cap);
                if (len >= (int)cap) len = (int)cap - 1;
                pos = len;
            }
        } else if (k == KEY_DOWN && history) {
            if (hpos < t->hist_n) {
                hpos++;
                const char *s = hpos == t->hist_n ? saved : t->history[hpos];
                len = (int)strlcpy(buf, s, cap);
                if (len >= (int)cap) len = (int)cap - 1;
                pos = len;
            }
        } else if (k == KEY_TAB) {
            if (term_complete) {
                buf[len] = 0;
                int save_cy = t->cy, save_cx = t->cx;
                t->cy = in.line + (in.col + len) / t->cols;
                t->cx = (in.col + len) % t->cols;
                if (term_complete(t, buf, cap, &len, &pos)) {
                    // a list of candidates was printed: start a fresh prompt
                    put_prompt(t, prompt);
                    in.line = t->cy;
                    in.col = t->cx;
                    in.extent = 0;
                } else {
                    t->cy = save_cy;
                    t->cx = save_cx;
                }
            }
        } else if (k >= 32 && k < 256 && !ctrl && len < (int)cap - 1) {
            memmove(buf + pos + 1, buf + pos, len - pos);
            buf[pos++] = (char)k;
            len++;
        }
        input_draw(&in, buf, len, pos);
    }
}

// ------------------------------------------------------------------ task output

Term *task_term(Task *t, bool create) {
    if (t->term) return t->term;
    if (!create || t->win) return NULL;
    Window *w = win_create(t, t->name, -1, -1, 64 * CW + PAD * 2, 30 * CH + PAD * 2, WF_RESIZABLE);
    if (!w) return NULL;
    t->term = term_create(w);
    t->own_term = true;
    return t->term;
}

void kputs(const char *s) { term_write(task_term(g_cur, true), s, strlen(s)); }

void kputc(char c) { term_write(task_term(g_cur, true), &c, 1); }

void kprintf(const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    term_write(task_term(g_cur, true), buf, MIN((usize)n, sizeof buf - 1));
}
