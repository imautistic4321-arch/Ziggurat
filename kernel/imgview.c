// imgview.c - the picture viewer. Opens any picture image.c can read, steps
// through the other pictures in the same folder, goes full screen, and plays
// animated GIFs.
//   Left / Right (or click, or the wheel)  previous / next picture
//   F or Enter  full screen          Esc  leave full screen, then close
#include "kernel.h"

#define MAXW 608
#define MAXH 404
#define BAR 12
#define MAXF 64

typedef struct {
    Window *win;
    char dir[192];
    char names[MAXF][64];
    int n, cur;
    Image im;
    bool ok, full;
    char err[200];
    int frame;
    u64 next_frame, caption_until;
    u8 *px;                         // the picture as screen pixels
    int pw, ph;
} View;

static void list_folder(View *v, const char *path) {
    strlcpy(v->dir, path, sizeof v->dir);
    char *slash = strrchr(v->dir, '/');
    const char *base = slash ? slash + 1 : path;
    char want[64];
    strlcpy(want, base, sizeof want);
    if (slash) *(slash == v->dir ? slash + 1 : slash) = 0;
    FsNode *d = fs_lookup("/", v->dir[0] ? v->dir : "/");
    v->n = 0;
    v->cur = 0;
    for (FsNode *c = d && d->dir ? d->child : NULL; c && v->n < MAXF; c = c->next) {
        if (c->dir || !img_is_image_name(c->name)) continue;
        if (!strcasecmp(c->name, want)) v->cur = v->n;
        strlcpy(v->names[v->n++], c->name, 64);
    }
    if (!v->n) { strlcpy(v->names[0], want, 64); v->n = 1; }
}

static void full_path(View *v, int i, char *out, usize cap) {
    usize l = strlen(v->dir);
    snprintf(out, cap, "%s%s%s", v->dir, l && v->dir[l - 1] == '/' ? "" : "/", v->names[i]);
}

static void message(View *v, const char *text) {
    Canvas *c = &v->win->canvas;
    g_clear(c, GRAY(3));
    g_text(c, 8, c->h / 2 - 4, text, C_LTGRAY, -1);
    c->dirty = true;
}

// sizes the window for the picture (or the whole screen) and turns it into pixels
static void prepare(View *v) {
    kfree(v->px);
    v->px = NULL;
    if (!v->ok) {
        if (v->full) win_resize(v->win, SCR_W, SCR_H);
        else win_resize(v->win, 400, 120);
        return;
    }
    int ow, oh;
    if (v->full) {
        win_resize(v->win, SCR_W, SCR_H);
        img_fit(v->im.w, v->im.h, SCR_W, SCR_H, &ow, &oh);
    } else {
        img_fit(v->im.w, v->im.h, MAXW, MAXH, &ow, &oh);
        win_resize(v->win, MAX(ow, 336), oh + BAR);
    }
    v->pw = ow;
    v->ph = oh;
    v->px = img_render(&v->im, v->frame, ow, oh, 0x202020);
}

static void load(View *v) {
    img_free(&v->im);
    char path[256];
    full_path(v, v->cur, path, sizeof path);
    win_set_title(v->win, v->names[v->cur]);
    message(v, "opening...");
    wm_dirty();
    task_yield();
    FsNode *f = fs_lookup("/", path);
    if (!f || f->dir) {
        snprintf(v->err, sizeof v->err, "no such picture: %s", path);
        v->ok = false;
    } else v->ok = img_decode(f->data, f->size, &v->im, v->err, sizeof v->err);
    v->frame = 0;
    v->next_frame = g_ticks + (v->ok && v->im.frames > 1 && v->im.delays ? (u64)MAX(v->im.delays[0], 20) : 0);
    v->caption_until = g_ticks + 2500;
    prepare(v);
}

static void draw(View *v) {
    Canvas *c = &v->win->canvas;
    int area_h = v->full ? c->h : c->h - BAR;
    g_clear(c, v->full ? C_BLACK : GRAY(2));
    if (!v->ok) {
        g_text(c, 8, 8, v->names[v->cur], C_YELLOW, -1);
        g_textn(c, 8, 24, v->err, c->w / 8 - 2, C_LTRED, -1);
    } else if (v->px) {
        Canvas pic = { v->px, v->pw, v->ph, 0, 0, v->pw, v->ph, false };
        g_blit(c, (c->w - v->pw) / 2, (area_h - v->ph) / 2, &pic);
    }
    char info[160];
    if (v->ok)
        snprintf(info, sizeof info, " %s  %dx%d %s%s  %d/%d ", v->names[v->cur], v->im.w, v->im.h, v->im.type,
                 v->im.frames > 1 ? " animated" : "", v->cur + 1, v->n);
    else snprintf(info, sizeof info, " %d/%d ", v->cur + 1, v->n);
    if (!v->full) {
        g_rect(c, 0, c->h - BAR, c->w, BAR, C_BLUE);
        g_textn(c, 2, c->h - BAR + 2, info, c->w / 8 - 1, C_WHITE, -1);
        const char *keys = "\x1B\x1A F Esc";
        int kw = (int)strlen(keys) * 8;
        if ((int)strlen(info) * 8 + kw + 8 < c->w) g_text(c, c->w - kw - 4, c->h - BAR + 2, keys, C_LTCYAN, -1);
    } else if (g_ticks < v->caption_until) {
        int w = (int)strlen(info) * 8;
        g_rect(c, 0, c->h - 10, MIN(w, c->w), 10, C_BLUE);
        g_textn(c, 0, c->h - 9, info, c->w / 8, C_WHITE, -1);
    }
    c->dirty = true;
}

static void viewer_task(void *arg) {
    View *v = kcalloc(sizeof *v);
    list_folder(v, (const char *)arg);
    v->win = win_create(g_cur, v->names[v->cur], -1, -1, 400, 120, WF_CLOSE_EV);
    if (!v->win) return;
    win_focus(v->win);
    load(v);
    draw(v);
    bool shown_caption = true;
    for (;;) {
        Event ev;
        bool any = false;
        while (win_poll(v->win, &ev)) {
            int step = 0;
            if (ev.type == EV_CLOSE) return;
            if (ev.type == EV_KEY) {
                int k = ev.key;
                if (k == KEY_ESC) {
                    if (v->full) { v->full = false; prepare(v); }
                    else return;
                } else if (k == 'f' || k == 'F' || k == KEY_ENTER) { v->full = !v->full; v->caption_until = g_ticks + 2500; prepare(v); }
                else if (k == KEY_RIGHT || k == KEY_DOWN || k == KEY_PGDN || k == ' ') step = 1;
                else if (k == KEY_LEFT || k == KEY_UP || k == KEY_PGUP || k == KEY_BKSP) step = -1;
                else if (k == KEY_HOME) { v->cur = 0; load(v); }
                else if (k == KEY_END) { v->cur = v->n - 1; load(v); }
            } else if (ev.type == EV_MDOWN) step = ev.key == 2 ? -1 : 1;
            else if (ev.type == EV_WHEEL) step = ev.wheel > 0 ? -1 : 1;
            else continue;
            if (step && v->n > 1) {
                v->cur = (v->cur + step + v->n) % v->n;
                load(v);
            }
            any = true;
        }
        // animated GIFs
        if (v->ok && v->im.frames > 1 && g_ticks >= v->next_frame) {
            v->frame = (v->frame + 1) % v->im.frames;
            int d = v->im.delays ? v->im.delays[v->frame] : 100;
            v->next_frame = g_ticks + (u64)MAX(d, 20);
            kfree(v->px);
            v->px = img_render(&v->im, v->frame, v->pw, v->ph, 0x202020);
            any = true;
        }
        bool cap = g_ticks < v->caption_until;
        if (cap != shown_caption) { shown_caption = cap; any = true; }
        if (any) draw(v);
        task_sleep(v->ok && v->im.frames > 1 ? 10 : 30);
    }
}

void image_open(const char *path) {
    char p[256];
    if (!img_find("/Home", path, p, sizeof p)) strlcpy(p, path, sizeof p);
    char *copy = kmalloc_sys(strlen(p) + 1);
    strcpy(copy, p);
    Task *t = task_create("Picture", viewer_task, copy, NULL, 256 * 1024);
    if (t) heap_set_owner(copy, t->id);
    else kfree(copy);
}
