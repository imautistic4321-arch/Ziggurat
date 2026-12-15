// clay_lib.c - the built-in functions and constants every Clay program can use,
// plus starting programs as tasks.
#include "clay.h"

#define BI(name) static i64 bi_##name(i64 *a, int n)
#define RET_F(x) return f_to_bits(x)

static Term *out_term(void) { return task_term(g_cur, true); }
static void need_ptr(const void *p, const char *fn);

// ------------------------------------------------------------------ windows / input

Window *clay_window(void) {
    Task *t = g_cur;
    if (t->gwin) return t->gwin;
    if (t->win && !(t->win->flags & WF_TERMINAL)) return t->gwin = t->win;
    if (t->win && t->own_term && !t->is_shell) {
        // a text program that starts drawing: trade the terminal for a canvas
        win_close(t->win);
        t->term = (t->parent && t->parent->term) ? t->parent->term : NULL;
        t->own_term = false;
    }
    Window *w = win_create(t, t->is_shell ? "Graphics" : t->name, -1, -1, 320, 240, 0);
    if (!w) task_raise("cannot open a window");
    t->gwin = w;
    if (!t->win) t->win = w;
    g_clear(&w->canvas, C_BLACK);
    win_focus(w);
    t->used_gfx = true;
    return w;
}

static Canvas *cv(void) { return &clay_window()->canvas; }

static Window *input_window(void) {
    Task *t = g_cur;
    if (t->gwin) return t->gwin;
    if (t->win) return t->win;
    if (t->term && t->term->win) return t->term->win;
    task_term(t, true);
    return t->win;
}

static void check_break(void) {
    if (g_cur->brk) task_check();
}

// moves window events into the task's own key buffer
static void pump_one(Window *w);

static void pump(void) {
    Window *w = input_window();
    if (!w) return;
    pump_one(w);
    Task *t = g_cur;
    if (t->gwin && t->win && t->win != t->gwin) pump_one(t->win);
}

static void pump_one(Window *w) {
    Task *t = g_cur;
    Event e;
    while (win_poll(w, &e)) {
        switch (e.type) {
        case EV_KEY: {
            int nk = (t->kh + 1) % 32;
            if (nk != t->kt) {
                t->keys[t->kh] = e.key;
                t->kh = nk;
            }
            break;
        }
        case EV_WHEEL:
            t->mouse_wheel += e.wheel;
            if (w->term) term_handle_scroll(w->term, &e);
            break;
        case EV_MDOWN:
            if (e.key == 1) t->clicks++;
            if (e.key == 2) t->rclicks++;
            break;
        case EV_CLOSE:
            if (w == t->gwin && t->is_shell) win_close(w);
            else task_exit();
            return;
        }
    }
}

static int pop_key(void) {
    Task *t = g_cur;
    if (t->kt == t->kh) return 0;
    int k = t->keys[t->kt];
    t->kt = (t->kt + 1) % 32;
    return k;
}

static void flush_term(void) {
    Window *w = input_window();
    if (w && w->term) term_render(w->term);
}

BI(GetKey) {
    for (;;) {
        pump();
        int k = pop_key();
        if (k) return k;
        check_break();
        task_sleep(20);
    }
}

BI(ScanKey) {
    pump();
    return pop_key();
}

BI(KeyDown) {
    int k = (int)ARG(0);
    if (k >= 'A' && k <= 'Z') k += 32;
    if (k < 0 || k >= KEY_COUNT) return 0;
    Window *w = input_window();
    if (w != win_focused()) return 0;
    return g_keydown[k] ? 1 : 0;
}

BI(MouseX) { Window *w = input_window(); return w ? g_mouse_x - w->x : 0; }
BI(MouseY) { Window *w = input_window(); return w ? g_mouse_y - w->y : 0; }
BI(MouseBtn) { Window *w = input_window(); return (w && w == win_focused()) ? g_mouse_btn : 0; }
BI(MouseWheel) { pump(); int v = g_cur->mouse_wheel; g_cur->mouse_wheel = 0; return v; }
BI(MouseClick) {
    pump();
    int right = n > 0 && ARG(0);
    int *c = right ? &g_cur->rclicks : &g_cur->clicks;
    int v = *c;
    *c = 0;
    return v;
}

BI(Window) {
    const char *title = SARG(0);
    int w = (int)ARG(1), h = (int)ARG(2);
    Task *t = g_cur;
    Window *win = clay_window();
    win_set_title(win, title ? title : t->name);
    win_resize(win, w, h);
    if (win->w != w || win->h != h) {}
    g_clear(&win->canvas, C_BLACK);
    wm_dirty();
    return 0;
}

BI(Title) { win_set_title(clay_window(), SARG(0) ? SARG(0) : ""); return 0; }
BI(Width) { return clay_window()->w; }
BI(Height) { return clay_window()->h; }

BI(Frame) {
    Window *w = clay_window();
    win_flip(w);
    check_break();
    pump();
    task_wait_frame();
    return 0;
}

// ------------------------------------------------------------------ drawing

BI(Clear) { g_clear(cv(), (int)(n ? ARG(0) : C_BLACK)); return 0; }
BI(Pixel) { g_pixel(cv(), (int)ARG(0), (int)ARG(1), (int)ARG(2)); return 0; }
BI(GetPixel) { return g_get(cv(), (int)ARG(0), (int)ARG(1)); }
BI(Line) { g_line(cv(), (int)ARG(0), (int)ARG(1), (int)ARG(2), (int)ARG(3), (int)ARG(4)); return 0; }
BI(Rect) { g_rect(cv(), (int)ARG(0), (int)ARG(1), (int)ARG(2), (int)ARG(3), (int)ARG(4)); return 0; }
BI(Box) { g_box(cv(), (int)ARG(0), (int)ARG(1), (int)ARG(2), (int)ARG(3), (int)ARG(4)); return 0; }
BI(Circle) { g_circle(cv(), (int)ARG(0), (int)ARG(1), (int)ARG(2), (int)ARG(3)); return 0; }
BI(Disc) { g_disc(cv(), (int)ARG(0), (int)ARG(1), (int)ARG(2), (int)ARG(3)); return 0; }
BI(Tri) {
    g_tri(cv(), (int)ARG(0), (int)ARG(1), (int)ARG(2), (int)ARG(3), (int)ARG(4), (int)ARG(5), (int)ARG(6));
    return 0;
}

BI(Text) {
    const char *s = SARG(2);
    if (!s) return 0;
    int scale = n > 4 ? (int)ARG(4) : 1;
    if (scale <= 1) return g_text(cv(), (int)ARG(0), (int)ARG(1), s, (int)ARG(3), -1);
    return g_text_big(cv(), (int)ARG(0), (int)ARG(1), s, (int)ARG(3), scale);
}

BI(TextBg) {
    const char *s = SARG(2);
    if (!s) return 0;
    return g_text(cv(), (int)ARG(0), (int)ARG(1), s, (int)ARG(3), (int)ARG(4));
}

BI(TextW) {
    const char *s = SARG(0);
    int scale = n > 1 ? (int)ARG(1) : 1;
    return s ? (i64)strlen(s) * 8 * MAX(1, scale) : 0;
}

BI(Sprite) {
    const u8 *d = (const u8 *)ARG(2);
    if (!d) return 0;
    g_sprite(cv(), (int)ARG(0), (int)ARG(1), d, (int)ARG(3), (int)ARG(4), n > 5 ? (int)ARG(5) : 1);
    return 0;
}

BI(Blit) {
    const u8 *d = (const u8 *)ARG(2);
    need_ptr(d, "Blit");
    Canvas *c = cv();
    int x = (int)ARG(0), y = (int)ARG(1), w = (int)ARG(3), h = (int)ARG(4);
    for (int r = 0; r < h; r++) {
        int yy = y + r;
        if (yy < c->cy0 || yy >= c->cy1) continue;
        int x0 = MAX(x, c->cx0), x1 = MIN(x + w, c->cx1);
        if (x0 < x1) memcpy(c->px + yy * c->w + x0, d + r * w + (x0 - x), x1 - x0);
    }
    c->dirty = true;
    return 0;
}

BI(Fill) {
    Canvas *c = cv();
    int x = (int)ARG(0), y = (int)ARG(1), col = (int)ARG(2);
    int target = g_get(c, x, y);
    if (target < 0 || target == col) return 0;
    int cap = 65536, sp = 0;
    i32 *stack = kmalloc(sizeof(i32) * 2 * cap);
    if (!stack) return 0;
    stack[sp++] = x;
    stack[sp++] = y;
    while (sp) {
        int py = stack[--sp], px = stack[--sp];
        if (g_get(c, px, py) != target) continue;
        int l = px, r = px;
        while (l > 0 && c->px[py * c->w + l - 1] == target) l--;
        while (r < c->w - 1 && c->px[py * c->w + r + 1] == target) r++;
        memset(c->px + py * c->w + l, col, r - l + 1);
        for (int k = l; k <= r; k++) {
            if (py > 0 && c->px[(py - 1) * c->w + k] == target && sp < cap * 2 - 2) { stack[sp++] = k; stack[sp++] = py - 1; }
            if (py < c->h - 1 && c->px[(py + 1) * c->w + k] == target && sp < cap * 2 - 2) { stack[sp++] = k; stack[sp++] = py + 1; }
        }
    }
    kfree(stack);
    c->dirty = true;
    return 0;
}

BI(Palette) {
    gfx_set_palette((int)ARG(0), (int)ARG(1), (int)ARG(2), (int)ARG(3));
    g_palette_task = g_cur->id;       // restored when this program ends
    return 0;
}
BI(PaletteReset) { gfx_default_palette(); return 0; }
BI(Rgb) { return gfx_rgb((int)ARG(0), (int)ARG(1), (int)ARG(2)); }

// ------------------------------------------------------------------ text output

static int format_args(char *buf, usize cap, i64 *a, int n, int first) {
    const char *fmt = SARG(first);
    if (!fmt) fmt = "(null)";
    i64 vals[32];
    int m = 0;
    for (int i = first + 1; i < n && m < 32; i++) vals[m++] = ARG(i);
    FmtArgs fa = { NULL, vals, m, 0 };
    return fmt_format(buf, cap, fmt, &fa);
}

BI(Print) {
    char buf[2048];
    int len = format_args(buf, sizeof buf, a, n, 0);
    term_write(out_term(), buf, MIN((usize)len, sizeof buf - 1));
    return 0;
}

BI(StrFmt) {
    char buf[2048];
    int len = format_args(buf, sizeof buf, a, n, 0);
    return (i64)kstrndup(buf, MIN((usize)len, sizeof buf - 1));
}

BI(StrPrint) {
    char *dst = (char *)ARG(0);
    need_ptr(dst, "StrPrint");
    char buf[256];
    int len = format_args(buf, sizeof buf, a, n, 1);
    len = MIN(len, (int)sizeof buf - 1);
    memcpy(dst, buf, len);
    dst[len] = 0;
    return (i64)dst;
}

BI(PutChar) { char c = (char)ARG(0); term_write(out_term(), &c, 1); return 0; }
BI(Cls) { term_clear(out_term()); return 0; }
BI(Fg) { term_color(out_term(), (int)ARG(0), -1); return 0; }
BI(Bg) { term_color(out_term(), -1, (int)ARG(0)); return 0; }

BI(GetStr) {
    Term *t = out_term();
    char buf[512];
    if (!term_readline(t, n ? SARG(0) : NULL, buf, sizeof buf, false)) {
        check_break();
        buf[0] = 0;
    }
    return (i64)kstrdup(buf);
}

BI(GetInt) {
    Term *t = out_term();
    char buf[64];
    if (!term_readline(t, n ? SARG(0) : NULL, buf, sizeof buf, false)) check_break();
    return strtoll(buf, NULL, 0);
}

BI(GetFloat) {
    Term *t = out_term();
    char buf[64];
    if (!term_readline(t, n ? SARG(0) : NULL, buf, sizeof buf, false)) check_break();
    RET_F(strtod(buf, NULL));
}

// ------------------------------------------------------------------ time / random / sound

BI(Ticks) { return (i64)g_ticks; }

BI(Sleep) {
    u64 end = g_ticks + (u64)MAX(0, ARG(0));
    while (g_ticks < end) {
        check_break();
        u64 left = end - g_ticks;
        task_sleep(left > 50 ? 50 : left);
    }
    return 0;
}

BI(Yield) { task_yield(); return 0; }
BI(Rand) { return (i64)(k_rand() >> 1); }
BI(RandInt) {
    i64 lo = ARG(0), hi = ARG(1);
    if (hi < lo) { i64 t = lo; lo = hi; hi = t; }
    return lo + (i64)(k_rand() % (u64)(hi - lo + 1));
}
BI(RandFloat) { RET_F((double)(k_rand() >> 11) / 9007199254740992.0); }
BI(Seed) { k_srand((u64)ARG(0)); return 0; }

static i64 now_part(int which) {
    DateTime d;
    rtc_now(&d);
    switch (which) {
    case 0: return d.year;
    case 1: return d.month;
    case 2: return d.day;
    case 3: return d.hour;
    case 4: return d.min;
    default: return d.sec;
    }
}
BI(Year) { return now_part(0); }
BI(Month) { return now_part(1); }
BI(Day) { return now_part(2); }
BI(Hour) { return now_part(3); }
BI(Minute) { return now_part(4); }
BI(Second) { return now_part(5); }

BI(Date) {
    DateTime d;
    rtc_now(&d);
    static const char *mon[12] = { "January", "February", "March", "April", "May", "June", "July",
                                   "August", "September", "October", "November", "December" };
    term_printf(out_term(), "%d %s %d, %02d:%02d:%02d\n", d.day, mon[(d.month - 1) % 12], d.year, d.hour, d.min, d.sec);
    return 0;
}

BI(Beep) { sound_beep((u32)(n > 0 ? ARG(0) : 880), (u32)(n > 1 ? ARG(1) : 120)); return 0; }
BI(Sound) { sound_tone((u32)MAX(0, ARG(0))); return 0; }
BI(Silence) { sound_stop(); return 0; }
BI(Play) { if (SARG(0)) sound_play(SARG(0)); return 0; }
BI(IsPlaying) { return sound_busy(); }

// ------------------------------------------------------------------ math

BI(Sin) { RET_F(k_sin(FARG(0))); }
BI(Cos) { RET_F(k_cos(FARG(0))); }
BI(Tan) { RET_F(k_tan(FARG(0))); }
BI(Atan) { RET_F(k_atan(FARG(0))); }
BI(Atan2) { RET_F(k_atan2(FARG(0), FARG(1))); }
BI(Sqrt) { double v = FARG(0); RET_F(v < 0 ? 0 : k_sqrt(v)); }
BI(Pow) { RET_F(k_pow(FARG(0), FARG(1))); }
BI(Exp) { RET_F(k_exp(FARG(0))); }
BI(Log) { RET_F(k_log(FARG(0))); }
BI(Floor) { RET_F(k_floor(FARG(0))); }
BI(Ceil) { RET_F(k_ceil(FARG(0))); }
BI(Round) { double v = FARG(0); return (i64)k_floor(v + 0.5); }
BI(FAbs) { RET_F(k_fabs(FARG(0))); }
BI(FMod) { RET_F(k_fmod(FARG(0), FARG(1))); }
BI(Lerp) { double x = FARG(0), y = FARG(1), t = FARG(2); RET_F(x + (y - x) * t); }
BI(Dist) {
    double dx = FARG(2) - FARG(0), dy = FARG(3) - FARG(1);
    RET_F(k_sqrt(dx * dx + dy * dy));
}
BI(Abs) { i64 v = ARG(0); return v < 0 ? -v : v; }
BI(Min) { return ARG(0) < ARG(1) ? ARG(0) : ARG(1); }
BI(Max) { return ARG(0) > ARG(1) ? ARG(0) : ARG(1); }
BI(Clamp) { i64 v = ARG(0), lo = ARG(1), hi = ARG(2); return v < lo ? lo : v > hi ? hi : v; }
BI(Sign) { i64 v = ARG(0); return v > 0 ? 1 : v < 0 ? -1 : 0; }

// ------------------------------------------------------------------ memory / strings

static void need_ptr(const void *p, const char *fn) {
    if (!p) {
        char m[80];
        snprintf(m, sizeof m, "%s got a NULL pointer", fn);
        task_raise(m);
    }
}

BI(MAlloc) {
    i64 sz = ARG(0);
    if (sz < 0 || sz > (1ll << 31)) task_raise("MAlloc: bad size");
    void *p = kcalloc((usize)sz);
    if (!p) task_raise("out of memory");
    return (i64)p;
}

BI(Free) {
    void *p = (void *)ARG(0);
    if (!p) return 0;
    if (!heap_valid(p)) task_raise("Free: this pointer did not come from MAlloc (or was freed twice)");
    kfree(p);
    return 0;
}

BI(ReAlloc) {
    void *p = (void *)ARG(0);
    i64 sz = ARG(1);
    if (p && !heap_valid(p)) task_raise("ReAlloc: this pointer did not come from MAlloc");
    void *q = kcalloc((usize)MAX(sz, 1));
    if (!q) task_raise("out of memory");
    if (p) {
        u64 old = ((u64 *)p)[-4] - 32;
        memcpy(q, p, MIN(old, (u64)sz));
        kfree(p);
    }
    return (i64)q;
}

BI(MemSet) { need_ptr((void *)ARG(0), "MemSet"); memset((void *)ARG(0), (int)ARG(1), (usize)ARG(2)); return ARG(0); }
BI(MemCpy) {
    need_ptr((void *)ARG(0), "MemCpy");
    need_ptr((void *)ARG(1), "MemCpy");
    memmove((void *)ARG(0), (void *)ARG(1), (usize)ARG(2));
    return ARG(0);
}
BI(StrLen) { need_ptr(SARG(0), "StrLen"); return (i64)strlen(SARG(0)); }
BI(StrCmp) { need_ptr(SARG(0), "StrCmp"); need_ptr(SARG(1), "StrCmp"); return strcmp(SARG(0), SARG(1)); }
BI(StrICmp) { need_ptr(SARG(0), "StrICmp"); need_ptr(SARG(1), "StrICmp"); return strcasecmp(SARG(0), SARG(1)); }
BI(StrCpy) { need_ptr((void *)ARG(0), "StrCpy"); need_ptr(SARG(1), "StrCpy"); strcpy((char *)ARG(0), SARG(1)); return ARG(0); }
BI(StrCat) {
    need_ptr((void *)ARG(0), "StrCat");
    need_ptr(SARG(1), "StrCat");
    char *d = (char *)ARG(0);
    strcpy(d + strlen(d), SARG(1));
    return ARG(0);
}
BI(StrNew) { need_ptr(SARG(0), "StrNew"); return (i64)kstrdup(SARG(0)); }
BI(StrFind) {
    need_ptr(SARG(0), "StrFind");
    need_ptr(SARG(1), "StrFind");
    const char *r = strstr(SARG(0), SARG(1));
    return r ? r - SARG(0) : -1;
}
BI(StrSub) {
    const char *s = SARG(0);
    need_ptr(s, "StrSub");
    i64 len = (i64)strlen(s), st = CLAMP(ARG(1), 0, len), cnt = n > 2 ? ARG(2) : len - st;
    cnt = CLAMP(cnt, 0, len - st);
    return (i64)kstrndup(s + st, (usize)cnt);
}
BI(StrToInt) { need_ptr(SARG(0), "StrToInt"); return strtoll(SARG(0), NULL, 0); }
BI(StrToFloat) { need_ptr(SARG(0), "StrToFloat"); RET_F(strtod(SARG(0), NULL)); }
BI(ToUpper) { return toupper((int)ARG(0)); }
BI(ToLower) { return tolower((int)ARG(0)); }
BI(IsDigit) { return isdigit((int)ARG(0)) ? 1 : 0; }
BI(IsAlpha) { return isalpha((int)ARG(0)) ? 1 : 0; }
BI(IsSpace) { return isspace((int)ARG(0)) ? 1 : 0; }

// ------------------------------------------------------------------ files

BI(FileRead) {
    need_ptr(SARG(0), "FileRead");
    FsNode *f = fs_lookup(g_cur->cwd, SARG(0));
    if (!f || f->dir) return 0;
    char *d = kmalloc(f->size + 1);
    memcpy(d, f->data, f->size);
    d[f->size] = 0;
    return (i64)d;
}

BI(FileSize) {
    need_ptr(SARG(0), "FileSize");
    FsNode *f = fs_lookup(g_cur->cwd, SARG(0));
    return (!f || f->dir) ? -1 : f->size;
}

BI(FileWrite) {
    need_ptr(SARG(0), "FileWrite");
    const char *d = SARG(1);
    i64 len = n > 2 ? ARG(2) : (d ? (i64)strlen(d) : 0);
    if (len < 0) len = 0;
    if (!d && len) task_raise("FileWrite got a NULL pointer");
    return fs_write(g_cur->cwd, SARG(0), d ? d : "", (u32)len) != NULL;
}

BI(FileExists) { need_ptr(SARG(0), "FileExists"); return fs_lookup(g_cur->cwd, SARG(0)) != NULL; }
BI(IsDir) { FsNode *f = SARG(0) ? fs_lookup(g_cur->cwd, SARG(0)) : NULL; return f && f->dir; }
BI(Del) { need_ptr(SARG(0), "Del"); return fs_remove(g_cur->cwd, SARG(0)); }
BI(MkDir) { need_ptr(SARG(0), "MkDir"); return fs_mkdir(g_cur->cwd, SARG(0)) != NULL; }
BI(Copy) { need_ptr(SARG(0), "Copy"); need_ptr(SARG(1), "Copy"); return fs_copy(g_cur->cwd, SARG(0), SARG(1)); }
BI(Move) { need_ptr(SARG(0), "Move"); need_ptr(SARG(1), "Move"); return fs_move(g_cur->cwd, SARG(0), SARG(1)); }

BI(Cd) {
    const char *p = n ? SARG(0) : "/Home";
    if (!p) p = "/Home";
    FsNode *d = fs_lookup(g_cur->cwd, p);
    if (!d || !d->dir) {
        term_printf(out_term(), "no such folder: %s\n", p);
        return 0;
    }
    fs_path_of(d, g_cur->cwd, sizeof g_cur->cwd);
    return 1;
}

BI(Pwd) { return (i64)g_cur->cwd; }

static void size_str(u32 sz, char *out, int cap) {
    if (sz < 10000) snprintf(out, cap, "%u B", sz);
    else if (sz < 10000000) snprintf(out, cap, "%u KB", (sz + 1023) / 1024);
    else snprintf(out, cap, "%u MB", sz >> 20);
}

BI(Dir) {
    const char *p = n && SARG(0) ? SARG(0) : ".";
    Term *t = out_term();
    FsNode *d = fs_lookup(g_cur->cwd, p);
    if (!d) { term_printf(t, "no such folder: %s\n", p); return 0; }
    if (!d->dir) { term_printf(t, "%s\n", d->name); return 0; }
    int files = 0, dirs = 0;
    for (FsNode *c = d->child; c; c = c->next) {
        DateTime dt;
        stamp_to_dt(c->mtime, &dt);
        char sz[16], when[24];
        snprintf(when, sizeof when, "%04d-%02d-%02d %02d:%02d", dt.year, dt.month, dt.day, dt.hour, dt.min);
        if (c->dir) {
            term_color(t, C_PURPLE, -1);
            term_printf(t, "  %-28s", c->name);
            term_color(t, C_DKGRAY, -1);
            term_printf(t, " %8s  %s\n", "folder", when);
            dirs++;
        } else {
            size_str(c->size, sz, sizeof sz);
            term_color(t, str_ends_with(c->name, ".cl") ? C_GREEN : C_BLUE, -1);
            term_printf(t, "  %-28s", c->name);
            term_color(t, C_DKGRAY, -1);
            term_printf(t, " %8s  %s\n", sz, when);
            files++;
        }
    }
    term_color(t, C_DKGRAY, -1);
    term_printf(t, "  %d folder%s, %d file%s\n", dirs, dirs == 1 ? "" : "s", files, files == 1 ? "" : "s");
    term_color(t, C_BLUE, -1);
    return 0;
}

BI(DirCount) {
    FsNode *d = fs_lookup(g_cur->cwd, n && SARG(0) ? SARG(0) : ".");
    return d && d->dir ? fs_count(d) : -1;
}

BI(DirName) {
    FsNode *d = fs_lookup(g_cur->cwd, SARG(0) ? SARG(0) : ".");
    if (!d || !d->dir) return 0;
    i64 i = ARG(1);
    for (FsNode *c = d->child; c; c = c->next, i--)
        if (i == 0) return (i64)kstrdup(c->name);
    return 0;
}

BI(Type) {
    need_ptr(SARG(0), "Type");
    FsNode *f = fs_lookup(g_cur->cwd, SARG(0));
    Term *t = out_term();
    if (!f || f->dir) { term_printf(t, "no such file: %s\n", SARG(0)); return 0; }
    term_write(t, (const char *)f->data, f->size);
    if (f->size && f->data[f->size - 1] != '\n') term_puts(t, "\n");
    return 0;
}

BI(Edit) {
    char path[256] = "";
    if (n && SARG(0)) fs_abspath(g_cur->cwd, SARG(0), path, sizeof path);
    edit_open(path[0] ? path : NULL);
    return 0;
}

BI(Run) {
    need_ptr(SARG(0), "Run");
    char path[256];
    if (!find_program(g_cur->cwd, SARG(0), path, sizeof path)) {
        term_printf(out_term(), "no program called %s\n", SARG(0));
        return 0;
    }
    return run_program(path, n > 1 ? SARG(1) : NULL, g_cur);
}

BI(Include) {
    need_ptr(SARG(0), "Include");
    if (!g_cur->clay) g_cur->clay = clay_new();
    char err[256];
    if (!clay_run_file(g_cur->clay, SARG(0), err, sizeof err)) task_raise(err);
    return 0;
}

BI(Args) { return (i64)g_cur->argline; }

// ------------------------------------------------------------------ system

BI(Exit) { task_exit(); }
BI(Kill) { task_kill((int)ARG(0)); return 0; }

BI(Ps) {
    Term *t = out_term();
    term_color(t, C_DKGRAY, -1);
    term_puts(t, "   ID  NAME                  WINDOW\n");
    term_color(t, C_BLUE, -1);
    for (int i = 0; i < MAX_TASKS; i++) {
        Task *k = task_at(i);
        if (!k) continue;
        term_printf(t, "  %3d  %-20s  %s%s\n", k->id, k->name, k->win ? k->win->title : "-",
                    k == g_cur ? "  (this one)" : "");
    }
    return 0;
}

BI(Mem) {
    u64 total, used, blocks;
    heap_stats(&total, &used, &blocks);
    term_printf(out_term(), "memory: %llu KB used of %llu MB (%llu blocks), %llu MB RAM\n",
                used >> 10, total >> 20, blocks, g_ram_bytes >> 20);
    return 0;
}

BI(Reboot) { if (g_fs_dirty) fs_sync(); reboot(); }
BI(Shutdown) { if (g_fs_dirty) fs_sync(); poweroff(); }
BI(DebugLog) { if (SARG(0)) klog("%s", SARG(0)); return 0; }
BI(Uptime) { return (i64)(g_ticks / 1000); }
BI(Help) { clay_help(n ? SARG(0) : NULL); return 0; }
BI(Version) { term_printf(out_term(), "%s %s\n", OS_NAME, OS_VERSION); return 0; }
BI(Learn) { kiln_open(0); return 0; }

// ------------------------------------------------------------------ pictures

static void img_complain(Term *t, const char *msg) {
    term_color(t, C_RED, -1);
    term_printf(t, "%s\n", msg);
    term_color(t, C_BLUE, -1);
}

// PrintImg("cat.png") or PrintImg(cat.png): shows a picture in the terminal, like Print
// shows text. Any picture format; the name is looked up here and then in /Images.
BI(PrintImg) {
    const char *name = SARG(0);
    need_ptr(name, "PrintImg");
    Term *t = out_term();
    Image im;
    char err[200], path[256];
    if (!img_load(g_cur->cwd, name, &im, path, sizeof path, err, sizeof err)) {
        img_complain(t, err);
        return 0;
    }
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    if (!t || t->cap) {                     // no screen (Kiln's checker, the serial line)
        char line[160];
        snprintf(line, sizeof line, "[picture %s %dx%d %s]\n", base, im.w, im.h, im.type);
        term_write(t, line, strlen(line));
        img_free(&im);
        return 1;
    }
    int maxw = t->cols * 8, maxh = MAX(8, t->rows - 3) * 8;
    if (n > 1 && ARG(1) > 0) maxw = MIN(maxw, (int)ARG(1));
    if (n > 2 && ARG(2) > 0) maxh = (int)ARG(2);
    int ow, oh;
    img_fit(im.w, im.h, maxw, maxh, &ow, &oh);
    u8 *px = img_render(&im, 0, ow, oh, g_palette[t->bg]);
    if (px) term_image(t, px, ow, oh);
    kfree(px);
    term_color(t, C_DKGRAY, -1);
    term_printf(t, "%s  %dx%d %s\n", base, im.w, im.h, im.type);
    term_color(t, C_BLUE, -1);
    img_free(&im);
    return 1;
}

// DrawImg("cat.png", x, y, w, h): draws a picture into your window. w and h are
// optional: leave them out for its own size (shrunk to fit the window if needed).
// Pictures are kept after the first draw, so drawing one every frame is fast.
typedef struct { char path[192]; int w, h, tid; u8 *px; int pw, ph; } ImgCache;
static ImgCache img_cache[6];
static int img_cache_next;

BI(DrawImg) {
    const char *name = SARG(0);
    need_ptr(name, "DrawImg");
    int x = n > 1 ? (int)ARG(1) : 0, y = n > 2 ? (int)ARG(2) : 0;
    int w = n > 3 ? (int)ARG(3) : 0, h = n > 4 ? (int)ARG(4) : 0;
    Canvas *c = cv();
    char path[256];
    if (!img_find(g_cur->cwd, name, path, sizeof path)) {
        char m[160];
        snprintf(m, sizeof m, "DrawImg: no picture called %s", name);
        task_raise(m);
    }
    ImgCache *hit = NULL;
    for (int i = 0; i < COUNT(img_cache); i++) {
        ImgCache *e = &img_cache[i];
        if (e->px && e->tid == g_cur->id && e->w == w && e->h == h && !strcmp(e->path, path)) { hit = e; break; }
    }
    if (!hit) {
        Image im;
        char err[200];
        FsNode *f = fs_lookup("/", path);
        if (!img_decode(f->data, f->size, &im, err, sizeof err)) task_raise(err);
        int ow = w, oh = h;
        if (w <= 0 && h <= 0) img_fit(im.w, im.h, c->w, c->h, &ow, &oh);
        else if (w <= 0) ow = MAX(1, (int)((i64)im.w * h / im.h));
        else if (h <= 0) oh = MAX(1, (int)((i64)im.h * w / im.w));
        u8 *px = img_render(&im, 0, ow, oh, 0);
        img_free(&im);
        if (!px) task_raise("DrawImg: out of memory");
        hit = &img_cache[img_cache_next++ % COUNT(img_cache)];
        kfree(hit->px);
        u8 *keep = kmalloc_sys((usize)ow * oh);
        memcpy(keep, px, (usize)ow * oh);
        kfree(px);
        strlcpy(hit->path, path, sizeof hit->path);
        hit->w = w; hit->h = h; hit->tid = g_cur->id;
        hit->px = keep; hit->pw = ow; hit->ph = oh;
    }
    Canvas pic = { hit->px, hit->pw, hit->ph, 0, 0, hit->pw, hit->ph, false };
    g_blit(c, x, y, &pic);
    return 0;
}

static int img_dim(const char *name, int which) {
    if (!name) return 0;
    Image im;
    char err[160];
    if (!img_load(g_cur->cwd, name, &im, NULL, 0, err, sizeof err)) return 0;
    int v = which ? im.h : im.w;
    img_free(&im);
    return v;
}
BI(ImgW) { return img_dim(SARG(0), 0); }

// ImgLoad("art.png", &w, &h): the picture's pixels, 4 bytes each (red, green, blue,
// alpha), for programs that draw from sprite sheets. Freed when the program ends.
BI(ImgLoad) {
    const char *name = SARG(0);
    need_ptr(name, "ImgLoad");
    Image im;
    char err[200];
    if (!img_load(g_cur->cwd, name, &im, NULL, 0, err, sizeof err)) task_raise(err);
    i64 *pw = (i64 *)ARG(1), *ph = (i64 *)ARG(2);
    if (pw) *pw = im.w;
    if (ph) *ph = im.h;
    kfree(im.delays);
    return (i64)im.rgba;
}
BI(ImgH) { return img_dim(SARG(0), 1); }

// Keyboard("se") picks a layout; Keyboard() tells which one is on
BI(Keyboard) {
    if (n && SARG(0) && SARG(0)[0]) {
        int i = kbd_find(SARG(0));
        if (i < 0) {
            char m[96];
            snprintf(m, sizeof m, "Keyboard: no layout called %s (us uk de fr es it pt se no dk ch dvorak colemak)", SARG(0));
            task_raise(m);
        }
        kbd_select(i);
    }
    return (i64)kbd_code(kbd_current());
}

BI(ShowImg) { image_open(SARG(0) ? SARG(0) : ""); return 0; }

BI(isalnum) { return isalnum((int)ARG(0)) != 0; }

#include "clay_libc.inc"

// ------------------------------------------------------------------ tables

const Builtin clay_builtins[] = {
    // text
    { "Print", bi_Print, 'v', "s.", "Print(fmt, ...)  prints text: %d int, %f float, %s string, %c char, %x hex" },
    { "PutChar", bi_PutChar, 'v', "i", "PutChar(c)  prints one character" },
    { "Cls", bi_Cls, 'v', "", "Cls()  clears the terminal" },
    { "Fg", bi_Fg, 'v', "i", "Fg(color)  sets the text color" },
    { "Bg", bi_Bg, 'v', "i", "Bg(color)  sets the text background" },
    { "GetStr", bi_GetStr, 's', "|s", "GetStr(prompt)  reads a line of text" },
    { "GetInt", bi_GetInt, 'i', "|s", "GetInt(prompt)  reads a whole number" },
    { "GetFloat", bi_GetFloat, 'f', "|s", "GetFloat(prompt)  reads a number" },
    { "StrFmt", bi_StrFmt, 's', "s.", "StrFmt(fmt, ...)  like Print, but returns a new string" },
    { "StrPrint", bi_StrPrint, 's', "ps.", "StrPrint(buf, fmt, ...)  like Print, into buf (up to 255 chars)" },
    // input
    { "GetKey", bi_GetKey, 'i', "", "GetKey()  waits for a key and returns it ('a', KEY_UP, ...)" },
    { "ScanKey", bi_ScanKey, 'i', "", "ScanKey()  returns the next key, or 0 if none was pressed" },
    { "KeyDown", bi_KeyDown, 'i', "i", "KeyDown(key)  is the key held down right now?" },
    { "MouseX", bi_MouseX, 'i', "", "MouseX()  mouse x inside your window" },
    { "MouseY", bi_MouseY, 'i', "", "MouseY()  mouse y inside your window" },
    { "MouseBtn", bi_MouseBtn, 'i', "", "MouseBtn()  held buttons: 1 left, 2 right, 4 middle" },
    { "MouseClick", bi_MouseClick, 'i', "|i", "MouseClick(right=0)  clicks since the last call" },
    { "MouseWheel", bi_MouseWheel, 'i', "", "MouseWheel()  wheel movement since the last call" },
    // graphics
    { "Window", bi_Window, 'v', "sii", "Window(title, w, h)  opens (or resizes) your window" },
    { "Title", bi_Title, 'v', "s", "Title(text)  changes your window's title" },
    { "Width", bi_Width, 'i', "", "Width()  width of your window" },
    { "Height", bi_Height, 'i', "", "Height()  height of your window" },
    { "Frame", bi_Frame, 'v', "", "Frame()  shows what you drew and waits for the next frame (60 per second)" },
    { "Clear", bi_Clear, 'v', "|i", "Clear(color)  fills the window" },
    { "Pixel", bi_Pixel, 'v', "iii", "Pixel(x, y, color)" },
    { "GetPixel", bi_GetPixel, 'i', "ii", "GetPixel(x, y)  color at x, y (-1 outside)" },
    { "Line", bi_Line, 'v', "iiiii", "Line(x1, y1, x2, y2, color)" },
    { "Rect", bi_Rect, 'v', "iiiii", "Rect(x, y, w, h, color)  filled rectangle" },
    { "Box", bi_Box, 'v', "iiiii", "Box(x, y, w, h, color)  rectangle outline" },
    { "Circle", bi_Circle, 'v', "iiii", "Circle(x, y, r, color)  outline" },
    { "Disc", bi_Disc, 'v', "iiii", "Disc(x, y, r, color)  filled circle" },
    { "Tri", bi_Tri, 'v', "iiiiiii", "Tri(x1, y1, x2, y2, x3, y3, color)  filled triangle" },
    { "Blit", bi_Blit, 'v', "iipii", "Blit(x, y, data, w, h)  copies u8 pixels, all of them (fast)" },
    { "Fill", bi_Fill, 'v', "iii", "Fill(x, y, color)  flood fill" },
    { "Text", bi_Text, 'i', "iisi|i", "Text(x, y, str, color, scale=1)  draws text, returns the x after it" },
    { "TextBg", bi_TextBg, 'i', "iisii", "TextBg(x, y, str, color, background)" },
    { "TextW", bi_TextW, 'i', "s|i", "TextW(str, scale=1)  width of text in pixels" },
    { "Sprite", bi_Sprite, 'v', "iipii|i", "Sprite(x, y, data, w, h, scale=1)  draws u8 pixels, 0 is see-through" },
    { "Palette", bi_Palette, 'v', "iiii", "Palette(index, r, g, b)  changes a palette color (all windows; put back when your program ends)" },
    { "PaletteReset", bi_PaletteReset, 'v', "", "PaletteReset()  puts the standard palette back" },
    { "Rgb", bi_Rgb, 'i', "iii", "Rgb(r, g, b)  nearest palette color" },
    // time, random, sound
    { "Ticks", bi_Ticks, 'i', "", "Ticks()  milliseconds since boot" },
    { "Sleep", bi_Sleep, 'v', "i", "Sleep(ms)" },
    { "Yield", bi_Yield, 'v', "", "Yield()  lets other programs run" },
    { "Rand", bi_Rand, 'i', "", "Rand()  random non-negative number" },
    { "RandInt", bi_RandInt, 'i', "ii", "RandInt(lo, hi)  random number from lo to hi" },
    { "RandFloat", bi_RandFloat, 'f', "", "RandFloat()  random float from 0 to 1" },
    { "Seed", bi_Seed, 'v', "i", "Seed(n)  restarts the random numbers" },
    { "Year", bi_Year, 'i', "", "Year()" },
    { "Month", bi_Month, 'i', "", "Month()" },
    { "Day", bi_Day, 'i', "", "Day()" },
    { "Hour", bi_Hour, 'i', "", "Hour()" },
    { "Minute", bi_Minute, 'i', "", "Minute()" },
    { "Second", bi_Second, 'i', "", "Second()" },
    { "Date", bi_Date, 'v', "", "Date()  prints the date and time" },
    { "Uptime", bi_Uptime, 'i', "", "Uptime()  seconds since boot" },
    { "Beep", bi_Beep, 'v', "|ii", "Beep(freq=880, ms=120)  plays a tone in the background" },
    { "Sound", bi_Sound, 'v', "i", "Sound(freq)  starts a tone (0 stops)" },
    { "Silence", bi_Silence, 'v', "", "Silence()  stops all sound" },
    { "Play", bi_Play, 'v', "s", "Play(\"T120 O4 C D E8 F8 G2\")  plays a melody in the background" },
    { "IsPlaying", bi_IsPlaying, 'i', "", "IsPlaying()  is a melody still playing?" },
    // math
    { "Sin", bi_Sin, 'f', "f", "Sin(radians)" },
    { "Cos", bi_Cos, 'f', "f", "Cos(radians)" },
    { "Tan", bi_Tan, 'f', "f", "Tan(radians)" },
    { "Atan", bi_Atan, 'f', "f", "Atan(x)" },
    { "Atan2", bi_Atan2, 'f', "ff", "Atan2(y, x)" },
    { "Sqrt", bi_Sqrt, 'f', "f", "Sqrt(x)" },
    { "Pow", bi_Pow, 'f', "ff", "Pow(x, y)" },
    { "Exp", bi_Exp, 'f', "f", "Exp(x)" },
    { "Log", bi_Log, 'f', "f", "Log(x)  natural logarithm" },
    { "Floor", bi_Floor, 'f', "f", "Floor(x)" },
    { "Ceil", bi_Ceil, 'f', "f", "Ceil(x)" },
    { "Round", bi_Round, 'i', "f", "Round(x)  nearest whole number" },
    { "FAbs", bi_FAbs, 'f', "f", "FAbs(x)  absolute value of a float" },
    { "FMod", bi_FMod, 'f', "ff", "FMod(x, y)" },
    { "Lerp", bi_Lerp, 'f', "fff", "Lerp(a, b, t)  a + (b - a) * t" },
    { "Dist", bi_Dist, 'f', "ffff", "Dist(x1, y1, x2, y2)" },
    { "Abs", bi_Abs, 'i', "i", "Abs(n)" },
    { "Min", bi_Min, 'i', "ii", "Min(a, b)" },
    { "Max", bi_Max, 'i', "ii", "Max(a, b)" },
    { "Clamp", bi_Clamp, 'i', "iii", "Clamp(v, lo, hi)" },
    { "Sign", bi_Sign, 'i', "i", "Sign(n)  -1, 0 or 1" },
    // memory and strings
    { "MAlloc", bi_MAlloc, 'p', "i", "MAlloc(bytes)  zeroed memory, freed when your program ends" },
    { "Free", bi_Free, 'v', "p", "Free(ptr)" },
    { "ReAlloc", bi_ReAlloc, 'p', "pi", "ReAlloc(ptr, bytes)" },
    { "MemSet", bi_MemSet, 'p', "pii", "MemSet(ptr, value, bytes)" },
    { "MemCpy", bi_MemCpy, 'p', "ppi", "MemCpy(dst, src, bytes)" },
    { "StrLen", bi_StrLen, 'i', "s", "StrLen(s)" },
    { "StrCmp", bi_StrCmp, 'i', "ss", "StrCmp(a, b)  0 when equal" },
    { "StrICmp", bi_StrICmp, 'i', "ss", "StrICmp(a, b)  like StrCmp, ignoring case" },
    { "StrCpy", bi_StrCpy, 's', "ss", "StrCpy(dst, src)" },
    { "StrCat", bi_StrCat, 's', "ss", "StrCat(dst, src)" },
    { "StrNew", bi_StrNew, 's', "s", "StrNew(s)  copy of a string" },
    { "StrFind", bi_StrFind, 'i', "ss", "StrFind(s, part)  position of part, or -1" },
    { "StrSub", bi_StrSub, 's', "si|i", "StrSub(s, start, count)  new string" },
    { "StrToInt", bi_StrToInt, 'i', "s", "StrToInt(s)" },
    { "StrToFloat", bi_StrToFloat, 'f', "s", "StrToFloat(s)" },
    { "ToUpper", bi_ToUpper, 'i', "i", "ToUpper(c)" },
    { "ToLower", bi_ToLower, 'i', "i", "ToLower(c)" },
    { "IsDigit", bi_IsDigit, 'i', "i", "IsDigit(c)" },
    { "IsAlpha", bi_IsAlpha, 'i', "i", "IsAlpha(c)" },
    { "IsSpace", bi_IsSpace, 'i', "i", "IsSpace(c)" },
    // files
    { "FileRead", bi_FileRead, 's', "s", "FileRead(path)  the whole file as a string, or NULL" },
    { "FileWrite", bi_FileWrite, 'i', "sp|i", "FileWrite(path, data, bytes=StrLen(data))" },
    { "FileSize", bi_FileSize, 'i', "s", "FileSize(path)  -1 if it does not exist" },
    { "FileExists", bi_FileExists, 'i', "s", "FileExists(path)" },
    { "IsDir", bi_IsDir, 'i', "s", "IsDir(path)" },
    { "Del", bi_Del, 'i', "s", "Del(path)  deletes a file or folder" },
    { "MkDir", bi_MkDir, 'i', "s", "MkDir(path)" },
    { "Copy", bi_Copy, 'i', "ss", "Copy(from, to)" },
    { "Move", bi_Move, 'i', "ss", "Move(from, to)  also renames" },
    { "Cd", bi_Cd, 'i', "|s", "Cd(path)  changes folder" },
    { "Pwd", bi_Pwd, 's', "", "Pwd()  the current folder" },
    { "Dir", bi_Dir, 'v', "|s", "Dir(path)  lists a folder" },
    { "DirCount", bi_DirCount, 'i', "|s", "DirCount(path)  entries in a folder" },
    { "DirName", bi_DirName, 's', "si", "DirName(path, i)  name of entry i" },
    { "Type", bi_Type, 'v', "s", "Type(path)  prints a file" },
    { "Edit", bi_Edit, 'v', "|s", "Edit(path)  opens the editor" },
    { "Run", bi_Run, 'i', "s|s", "Run(program, args)  starts a program, returns its task id" },
    { "Include", bi_Include, 'v', "s", "Include(path)  compiles and runs a file here" },
    { "Args", bi_Args, 's', "", "Args()  the arguments your program was started with" },
    // system
    { "Exit", bi_Exit, 'v', "", "Exit()  ends your program" },
    { "Kill", bi_Kill, 'v', "i", "Kill(id)  ends a task" },
    { "Ps", bi_Ps, 'v', "", "Ps()  lists tasks" },
    { "Mem", bi_Mem, 'v', "", "Mem()  memory use" },
    { "Reboot", bi_Reboot, 'v', "", "Reboot()" },
    { "Shutdown", bi_Shutdown, 'v', "", "Shutdown()" },
    { "DebugLog", bi_DebugLog, 'v', "s", "DebugLog(text)  writes to the serial debug log" },
    { "Help", bi_Help, 'v', "|s", "Help(name)  help on a function, or the whole list" },
    { "Version", bi_Version, 'v', "", "Version()" },
    { "Learn", bi_Learn, 'v', "", "Learn()  opens Kiln, the interactive Clay course" },
    // pictures
    { "PrintImg", bi_PrintImg, 'v', "s|ii", "PrintImg(\"cat.png\", maxw, maxh)  shows a picture in the terminal (any format; quotes optional)" },
    { "DrawImg", bi_DrawImg, 'v', "s|iiii", "DrawImg(\"cat.png\", x, y, w, h)  draws a picture in your window" },
    { "ShowImg", bi_ShowImg, 'v', "s", "ShowImg(\"cat.png\")  opens a picture in the viewer" },
    { "Keyboard", bi_Keyboard, 's', "|s", "Keyboard(\"se\")  picks a keyboard layout, Keyboard() gives the current one" },
    { "ImgLoad", bi_ImgLoad, 'p', "spp", "ImgLoad(\"art.png\", &w, &h)  a picture's pixels as bytes: red, green, blue, alpha" },
    { "ImgW", bi_ImgW, 'i', "s", "ImgW(\"cat.png\")  width of a picture (0 if it can't be read)" },
    { "ImgH", bi_ImgH, 'i', "s", "ImgH(\"cat.png\")  height of a picture (0 if it can't be read)" },
    // ---- C standard library (for .c and .cpp programs; Clay can use them too)
    { "printf", bi_printf, 'i', "s.", "printf(fmt, ...)  C printf" },
    { "puts", bi_puts, 'i', "s", "puts(s)  prints s and a newline" },
    { "putchar", bi_putchar, 'i', "i", "putchar(c)" },
    { "getchar", bi_getchar, 'i', "", "getchar()  next typed character" },
    { "scanf", bi_scanf, 'i', "s.", "scanf(fmt, &x, ...)  reads typed input (%d %ld %f %lf %s %c)" },
    { "sprintf", bi_sprintf, 'i', "ps.", "sprintf(buf, fmt, ...)" },
    { "snprintf", bi_snprintf, 'i', "pis.", "snprintf(buf, size, fmt, ...)" },
    { "fopen", bi_fopen, 'p', "s|s", "fopen(path, mode)  FILE* or NULL" },
    { "fclose", bi_fclose, 'i', "p", "fclose(f)  saves files opened for writing" },
    { "fflush", bi_fflush, 'i', "|p", "fflush(f)" },
    { "fprintf", bi_fprintf, 'i', "ps.", "fprintf(f, fmt, ...)  f can be stdout or stderr" },
    { "fputs", bi_fputs, 'i', "sp", "fputs(s, f)" },
    { "fputc", bi_fputc, 'i', "ip", "fputc(c, f)" },
    { "fgetc", bi_fgetc, 'i', "p", "fgetc(f)  EOF at the end" },
    { "fgets", bi_fgets, 'p', "pip", "fgets(buf, size, f)  f can be stdin" },
    { "fread", bi_fread, 'i', "piip", "fread(buf, size, count, f)" },
    { "fwrite", bi_fwrite, 'i', "piip", "fwrite(buf, size, count, f)" },
    { "feof", bi_feof, 'i', "p", "feof(f)" },
    { "remove", bi_remove, 'i', "s", "remove(path)" },
    { "malloc", bi_malloc, 'p', "i", "malloc(bytes)" },
    { "calloc", bi_calloc, 'p', "ii", "calloc(count, size)" },
    { "realloc", bi_c_realloc, 'p', "pi", "realloc(ptr, bytes)" },
    { "free", bi_free, 'v', "p", "free(ptr)" },
    { "__free0", bi___free0, 'v', "p", "" },
    { "memset", bi_MemSet, 'p', "pii", "memset(ptr, value, bytes)" },
    { "memcpy", bi_MemCpy, 'p', "ppi", "memcpy(dst, src, bytes)" },
    { "memmove", bi_MemCpy, 'p', "ppi", "memmove(dst, src, bytes)" },
    { "memcmp", bi_memcmp, 'i', "ppi", "memcmp(a, b, bytes)" },
    { "strlen", bi_StrLen, 'i', "s", "strlen(s)" },
    { "strcpy", bi_StrCpy, 's', "ss", "strcpy(dst, src)" },
    { "strncpy", bi_strncpy, 's', "ssi", "strncpy(dst, src, n)" },
    { "strcmp", bi_StrCmp, 'i', "ss", "strcmp(a, b)" },
    { "strncmp", bi_strncmp, 'i', "ssi", "strncmp(a, b, n)" },
    { "strcat", bi_StrCat, 's', "ss", "strcat(dst, src)" },
    { "strncat", bi_strncat, 's', "ssi", "strncat(dst, src, n)" },
    { "strchr", bi_strchr, 's', "si", "strchr(s, c)" },
    { "strrchr", bi_strrchr, 's', "si", "strrchr(s, c)" },
    { "strstr", bi_strstr, 's', "ss", "strstr(s, part)" },
    { "strdup", bi_StrNew, 's', "s", "strdup(s)" },
    { "atoi", bi_atoi, 'i', "s", "atoi(s)" },
    { "atol", bi_atol, 'i', "s", "atol(s)" },
    { "atof", bi_atof, 'f', "s", "atof(s)" },
    { "strtol", bi_strtol, 'i', "spi", "strtol(s, &end, base)" },
    { "strtod", bi_strtod, 'f', "sp", "strtod(s, &end)" },
    { "abs", bi_Abs, 'i', "i", "abs(n)" },
    { "labs", bi_Abs, 'i', "i", "labs(n)" },
    { "rand", bi_c_rand, 'i', "", "rand()  0 .. RAND_MAX" },
    { "srand", bi_c_srand, 'v', "i", "srand(seed)" },
    { "time", bi_c_time, 'i', "|p", "time(NULL)  seconds since 1970" },
    { "clock", bi_clock, 'i', "", "clock()  milliseconds (CLOCKS_PER_SEC is 1000)" },
    { "exit", bi_c_exit, 'v', "|i", "exit(code)" },
    { "sleep", bi_c_sleep, 'i', "i", "sleep(seconds)" },
    { "usleep", bi_usleep, 'i', "i", "usleep(microseconds)" },
    { "assert", bi_c_assert, 'v', "i", "assert(condition)" },
    { "sqrt", bi_Sqrt, 'f', "f", "sqrt(x)" },
    { "sin", bi_Sin, 'f', "f", "sin(x)" },
    { "cos", bi_Cos, 'f', "f", "cos(x)" },
    { "tan", bi_Tan, 'f', "f", "tan(x)" },
    { "atan", bi_Atan, 'f', "f", "atan(x)" },
    { "atan2", bi_Atan2, 'f', "ff", "atan2(y, x)" },
    { "pow", bi_Pow, 'f', "ff", "pow(x, y)" },
    { "exp", bi_Exp, 'f', "f", "exp(x)" },
    { "log", bi_Log, 'f', "f", "log(x)" },
    { "log10", bi_log10, 'f', "f", "log10(x)" },
    { "floor", bi_Floor, 'f', "f", "floor(x)" },
    { "ceil", bi_Ceil, 'f', "f", "ceil(x)" },
    { "fabs", bi_FAbs, 'f', "f", "fabs(x)" },
    { "fmod", bi_FMod, 'f', "ff", "fmod(x, y)" },
    { "round", bi_Round, 'i', "f", "round(x)" },
    { "toupper", bi_ToUpper, 'i', "i", "toupper(c)" },
    { "tolower", bi_ToLower, 'i', "i", "tolower(c)" },
    { "isdigit", bi_IsDigit, 'i', "i", "isdigit(c)" },
    { "isalpha", bi_IsAlpha, 'i', "i", "isalpha(c)" },
    { "isspace", bi_IsSpace, 'i', "i", "isspace(c)" },
    { "isalnum", bi_isalnum, 'i', "i", "isalnum(c)" },
    { "isupper", bi_isupper, 'i', "i", "isupper(c)" },
    { "islower", bi_islower, 'i', "i", "islower(c)" },
    { "ispunct", bi_ispunct, 'i', "i", "ispunct(c)" },
    // ---- C++ runtime
    { "to_string", bi_to_string, 's', "i", "to_string(n)  (C++)" },
    { "stoi", bi_stoi, 'i', "s", "stoi(s)  (C++)" },
    { "stod", bi_stod, 'f', "s", "stod(s)  (C++)" },
    { "__out_int", bi___out_int, 'v', "i", "" },
    { "__out_uint", bi___out_uint, 'v', "i", "" },
    { "__out_ptr", bi___out_ptr, 'v', "i", "" },
    { "__out_float", bi___out_float, 'v', "f", "" },
    { "__out_char", bi___out_char, 'v', "i", "" },
    { "__out_str", bi___out_str, 'v', "s", "" },
    { "__cin_int", bi___cin_int, 'i', "", "" },
    { "__cin_float", bi___cin_float, 'f', "", "" },
    { "__cin_char", bi___cin_char, 'i', "", "" },
    { "__cin_word", bi___cin_word, 's', "", "" },
    { "__cin_into", bi___cin_into, 'v', "p", "" },
    { "__getline", bi___getline, 's', "", "" },
    { "__strjoin", bi___strjoin, 's', "ss", "" },
    { "__strjoinc", bi___strjoinc, 's', "si", "" },
    { "__strjoinc_l", bi___strjoinc_l, 's', "is", "" },
    { "__strcmp0", bi___strcmp0, 'i', "ss", "" },
    { "__strlen0", bi___strlen0, 'i', "s", "" },
    { "__strfind", bi___strfind, 'i', "si", "" },
};
const int clay_nbuiltins = COUNT(clay_builtins);

const BiConst clay_consts[] = {
    { "BLACK", C_BLACK }, { "BLUE", C_BLUE }, { "GREEN", C_GREEN }, { "CYAN", C_CYAN },
    { "RED", C_RED }, { "PURPLE", C_PURPLE }, { "ORANGE", C_ORANGE }, { "LTGRAY", C_LTGRAY },
    { "DKGRAY", C_DKGRAY }, { "LTBLUE", C_LTBLUE }, { "LTGREEN", C_LTGREEN }, { "LTCYAN", C_LTCYAN },
    { "LTRED", C_LTRED }, { "PINK", C_PINK }, { "YELLOW", C_YELLOW }, { "WHITE", C_WHITE },
    { "BROWN", 130 }, { "GRAY", 244 }, { "TRANSPARENT", -1 },
    { "KEY_BKSP", KEY_BKSP }, { "KEY_TAB", KEY_TAB }, { "KEY_ENTER", KEY_ENTER }, { "KEY_ESC", KEY_ESC },
    { "KEY_SPACE", KEY_SPACE }, { "KEY_UP", KEY_UP }, { "KEY_DOWN", KEY_DOWN }, { "KEY_LEFT", KEY_LEFT },
    { "KEY_RIGHT", KEY_RIGHT }, { "KEY_HOME", KEY_HOME }, { "KEY_END", KEY_END }, { "KEY_PGUP", KEY_PGUP },
    { "KEY_PGDN", KEY_PGDN }, { "KEY_INS", KEY_INS }, { "KEY_DEL", KEY_DEL },
    { "KEY_F1", KEY_F1 }, { "KEY_F2", KEY_F2 }, { "KEY_F3", KEY_F3 }, { "KEY_F4", KEY_F4 },
    { "KEY_F5", KEY_F5 }, { "KEY_F6", KEY_F6 }, { "KEY_F7", KEY_F7 }, { "KEY_F8", KEY_F8 },
    { "KEY_F9", KEY_F9 }, { "KEY_F10", KEY_F10 }, { "KEY_F11", KEY_F11 }, { "KEY_F12", KEY_F12 },
    { "KEY_SHIFT", KEY_SHIFT }, { "KEY_CTRL", KEY_CTRL }, { "KEY_ALT", KEY_ALT },
    { "MOUSE_LEFT", 1 }, { "MOUSE_RIGHT", 2 }, { "MOUSE_MIDDLE", 4 },
    { "SCREEN_W", SCR_W }, { "SCREEN_H", SCR_H },
    { "PI", 0, 3.14159265358979323846, true }, { "TAU", 0, 6.28318530717958647692, true },
    { "E", 0, 2.71828182845904523536, true },
    { "EOF", -1 }, { "stdin", 1 }, { "stdout", 2 }, { "stderr", 3 }, { "RAND_MAX", 0x7FFFFFFF },
    { "INT_MAX", 0x7FFFFFFF }, { "INT_MIN", -0x7FFFFFFFLL - 1 }, { "UINT_MAX", 0xFFFFFFFFLL },
    { "LONG_MAX", 0x7FFFFFFFFFFFFFFFLL }, { "LONG_MIN", (i64)0x8000000000000000ULL },
    { "LLONG_MAX", 0x7FFFFFFFFFFFFFFFLL }, { "CHAR_BIT", 8 }, { "CHAR_MAX", 127 },
    { "EXIT_SUCCESS", 0 }, { "EXIT_FAILURE", 1 }, { "CLOCKS_PER_SEC", 1000 }, { "BUFSIZ", 4096 },
    { "SEEK_SET", 0 }, { "SEEK_CUR", 1 }, { "SEEK_END", 2 },
    { "M_PI", 0, 3.14159265358979323846, true }, { "M_E", 0, 2.71828182845904523536, true },
};
const int clay_nconsts = COUNT(clay_consts);

void clay_lib_init(void) {}

void clay_help(const char *topic) {
    Term *t = out_term();
    if (topic && *topic) {
        bool any = false;
        for (int i = 0; i < clay_nbuiltins; i++) {
            if (strncasecmp(clay_builtins[i].name, topic, strlen(topic))) continue;
            term_color(t, C_RED, -1);
            term_printf(t, "%s\n", clay_builtins[i].help);
            any = true;
        }
        term_color(t, C_BLUE, -1);
        if (!any) term_printf(t, "nothing called %s. Try Help; for the list.\n", topic);
        return;
    }
    term_color(t, C_RED, -1);
    term_puts(t, "Built-in functions (Help(\"Line\") shows one):\n");
    term_color(t, C_BLUE, -1);
    int col = 0;
    for (int i = 0; i < clay_nbuiltins; i++) {
        if (clay_builtins[i].name[0] == '_' || !isupper(clay_builtins[i].name[0])) continue;
        term_printf(t, "%-12s", clay_builtins[i].name);
        if (++col == MAX(1, t->cols / 12)) { term_puts(t, "\n"); col = 0; }
    }
    if (col) term_puts(t, "\n");
    term_color(t, C_DKGRAY, -1);
    term_puts(t, "Colors: BLACK BLUE GREEN CYAN RED PURPLE ORANGE LTGRAY DKGRAY LTBLUE\n"
                 "        LTGREEN LTCYAN LTRED PINK YELLOW WHITE (0-15), 16-255 more colors\n"
                 "Keys: KEY_UP KEY_DOWN KEY_LEFT KEY_RIGHT KEY_ENTER KEY_ESC KEY_SPACE ...\n");
    term_color(t, C_BLUE, -1);
}

// ------------------------------------------------------------------ programs

typedef struct {
    char path[256];
    char args[160];
} RunArgs;

static void message_task(void *arg) {
    char *msg = arg;
    Term *t = task_term(g_cur, true);
    term_color(t, C_RED, -1);
    term_puts(t, msg);
    term_color(t, C_DKGRAY, -1);
    term_puts(t, "\n\npress any key to close");
    kfree(msg);
    term_getkey(t);
}

static void show_message(const char *title, const char *msg) {
    char *copy = kmalloc_sys(strlen(msg) + 1);
    strcpy(copy, msg);
    Task *t = task_create(title, message_task, copy, NULL, 64 * 1024);
    if (t) heap_set_owner(copy, t->id);
}

static void program_main(void *arg) {
    RunArgs ra = *(RunArgs *)arg;
    kfree(arg);
    Task *t = g_cur;
    strlcpy(t->argline, ra.args, sizeof t->argline);
    t->clay = clay_new();
    char err[300];
    u64 catcher[10];
    if (k_setjmp(catcher)) {
        // a crash or Ctrl+C in the program
        char msg[300];
        snprintf(msg, sizeof msg, "%s stopped: %s", t->name, t->fault);
        if (!strncmp(t->fault, "interrupted", 11) && !t->term) task_exit();
        if (t->term) {
            term_color(t->term, C_RED, -1);
            term_printf(t->term, "%s\n", msg);
            term_color(t->term, C_BLUE, -1);
        } else {
            show_message("Crash", msg);
        }
        task_exit();
    }
    t->catch_buf = catcher;
    bool ok = clay_run_file(t->clay, ra.path, err, sizeof err);
    t->catch_buf = NULL;
    if (!ok) {
        if (t->term) {
            term_color(t->term, C_RED, -1);
            term_printf(t->term, "%s\n", err);
            term_color(t->term, C_BLUE, -1);
        } else {
            show_message("Error", err);
        }
        return;
    }
    // finished: a picture stays up until the window is closed or Esc is pressed
    if (t->win && !(t->win->flags & WF_TERMINAL)) {
        Window *w = t->win;
        win_flip(w);
        for (;;) {
            Event e;
            while (win_poll(w, &e)) {
                if (e.type == EV_CLOSE) return;
                if (e.type == EV_KEY && (e.key == KEY_ESC || e.key == KEY_ENTER)) return;
            }
            task_sleep(100);
        }
    }
    if (t->own_term && t->term) {
        term_color(t->term, C_DKGRAY, -1);
        term_puts(t->term, "\n(finished - press any key to close)");
        term_getkey(t->term);
    }
}

bool find_program(const char *cwd, const char *name, char *out, usize cap) {
    static const char *dirs[] = { NULL, "/Home", "/Apps", "/Games", "/Demos" };
    for (int i = 0; i < COUNT(dirs); i++) {
        const char *base = dirs[i] ? dirs[i] : cwd;
        for (int ext = 0; ext < 2; ext++) {
            char tryp[256];
            if (i && name[0] == '/') continue;
            snprintf(tryp, sizeof tryp, "%s%s", name, ext ? ".cl" : "");
            FsNode *f = fs_lookup(base, tryp);
            if (f && !f->dir) {
                fs_path_of(f, out, cap);
                return true;
            }
            if (f && f->dir && !ext) {                 // a program in a folder: Name/Name.cl
                char inner[256];
                snprintf(inner, sizeof inner, "%s/%s.cl", tryp, f->name);
                FsNode *g = fs_lookup(base, inner);
                if (g && !g->dir) {
                    fs_path_of(g, out, cap);
                    return true;
                }
            }
        }
    }
    return false;
}

int run_program(const char *path, const char *args, Task *parent) {
    RunArgs *ra = kmalloc_sys(sizeof *ra);
    strlcpy(ra->path, path, sizeof ra->path);
    strlcpy(ra->args, args ? args : "", sizeof ra->args);
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    char name[32];
    strlcpy(name, base, sizeof name);
    if (str_ends_with(name, ".cl")) name[strlen(name) - 3] = 0;
    Task *t = task_create(name, program_main, ra, parent, 2 * 1024 * 1024);
    if (!t) {
        kfree(ra);
        return 0;
    }
    heap_set_owner(ra, t->id);
    return t->id;
}
