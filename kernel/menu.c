// menu.c - the game menu: tabs for Games / Demos / Apps / Home, a grid of
// pixel-art icons, and a description panel. A program's icon comes from
// "//@" comment lines in its own source (16 lines of 16 characters).
// The IMAGES tab lists the pictures in /Images, with thumbnails made from them.
#include "kernel.h"
#include "icons.h"

#define CELL_W 100
#define CELL_H 66
#define COLS 4
#define ROWS 3
#define STRIP 18
#define PANEL 42
#define MW (CELL_W * COLS + 8)
#define MH (STRIP + CELL_H * ROWS + PANEL)
#define MAXI 48
#define NTABS 5
#define IMG_TAB 3

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static u8 icon_color(char c) {
    int v = hexval(c);
    if (v < 0) return 0;          // see-through
    return v == 0 ? 16 : (u8)v;   // black stays visible (16 is black in the color cube)
}

void icon_from_art(const char *const art[16], u8 out[256]) {
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) out[y * 16 + x] = icon_color(art[y][x]);
}

bool icon_from_source(const char *src, u32 len, u8 out[256]) {
    int row = 0;
    const char *p = src, *end = src + len;
    memset(out, 0, 256);
    while (p < end && row < 16) {
        const char *nl = p;
        while (nl < end && *nl != '\n') nl++;
        if (nl - p >= 4 && p[0] == '/' && p[1] == '/' && p[2] == '@') {
            const char *q = p + 3;
            if (q < nl && *q == ' ') q++;
            for (int x = 0; x < 16 && q + x < nl; x++) out[row * 16 + x] = icon_color(q[x]);
            row++;
        }
        p = nl + 1;
    }
    return row > 0;
}

void g_icon(Canvas *c, int x, int y, const u8 *pix, int scale) {
    g_sprite(c, x, y, pix, 16, 16, scale);
}

// ------------------------------------------------------------------ the menu window

typedef struct {
    char name[32];
    char path[160];
    char desc[96];
    u8 icon[256];
    bool has_icon;
    bool is_img;                    // a picture: opens in the viewer
    int thumb;                      // index in the thumbnail cache, -1 not made yet, -2 unreadable
} Item;

// thumbnails survive closing the menu; a picture is only decoded again if it changed
typedef struct { char path[160]; u32 size, mtime; int w, h, tw, th; char type[12]; u8 px[32 * 32]; } Thumb;
static Thumb thumbs[MAXI];
static int nthumbs;

static int thumb_find(const char *path, FsNode *f) {
    for (int i = 0; i < nthumbs; i++)
        if (!strcmp(thumbs[i].path, path) && thumbs[i].size == f->size && thumbs[i].mtime == f->mtime) return i;
    return -1;
}

static int thumb_make(const char *path) {
    FsNode *f = fs_lookup("/", path);
    if (!f || f->dir) return -2;
    int i = thumb_find(path, f);
    if (i >= 0) return i;
    Image im;
    char err[160];
    if (!img_decode(f->data, f->size, &im, err, sizeof err)) return -2;
    i = nthumbs < MAXI ? nthumbs++ : (int)(g_ticks % MAXI);
    Thumb *t = &thumbs[i];
    strlcpy(t->path, path, sizeof t->path);
    t->size = f->size;
    t->mtime = f->mtime;
    t->w = im.w;
    t->h = im.h;
    strlcpy(t->type, im.type, sizeof t->type);
    img_fit(im.w, im.h, 32, 32, &t->tw, &t->th);
    u8 *px = img_render(&im, 0, t->tw, t->th, 0xFFFFFF);
    img_free(&im);
    if (!px) return -2;
    memcpy(t->px, px, (usize)t->tw * t->th);
    kfree(px);
    return i;
}

typedef struct {
    Window *win;
    int tab;
    Item items[MAXI];
    int n, sel, scroll;
    int hover;
} Menu;

static const char *tab_names[NTABS] = { "GAMES", "DEMOS", "APPS", "IMAGES", "HOME" };
static const char *tab_dirs[NTABS] = { "/Games", "/Demos", "/Apps", "/Images", "/Home" };
static const int tab_cols[NTABS] = { C_RED, C_PURPLE, C_GREEN, C_ORANGE, C_BLUE };

static void scan(Menu *m) {
    m->n = 0;
    m->sel = 0;
    m->scroll = 0;
    static const char *img_dirs[2] = { "/Images", "/Home/Screenshots" };
    for (int pass = 0; pass < (m->tab == IMG_TAB ? 2 : 1); pass++) {
    const char *dir = m->tab == IMG_TAB ? img_dirs[pass] : tab_dirs[m->tab];
    FsNode *d = fs_lookup("/", dir);
    for (FsNode *c = d && d->dir ? d->child : NULL; c && m->n < MAXI; c = c->next) {
        bool pic = m->tab == IMG_TAB && img_is_image_name(c->name);
        FsNode *folder = NULL;                   // a program in a folder of its own: Name/Name.cl
        if (c->dir && !pic && m->tab != IMG_TAB) {
            char inner[160];
            snprintf(inner, sizeof inner, "%s/%s/%s.cl", dir, c->name, c->name);
            FsNode *g = fs_lookup("/", inner);
            if (!g || g->dir) continue;
            folder = c;
            c = g;
        }
        if (c->dir || (!pic && !str_ends_with(c->name, ".cl"))) continue;
        Item *it = &m->items[m->n++];
        memset(it, 0, sizeof *it);
        strlcpy(it->name, c->name, sizeof it->name);
        { char *dot = strrchr(it->name, '.'); if (dot) *dot = 0; }
        if (folder) snprintf(it->path, sizeof it->path, "%s/%s/%s", dir, folder->name, c->name);
        else snprintf(it->path, sizeof it->path, "%s/%s", dir, c->name);
        if (pic) {
            it->is_img = true;
            it->thumb = thumb_find(it->path, c);
            snprintf(it->desc, sizeof it->desc, "%s, %u KB", c->name, (c->size + 1023) / 1024);
            continue;
        }
        it->has_icon = icon_from_source((const char *)c->data, c->size, it->icon);
        // description: the first comment line, after "Name - "
        const char *s = (const char *)c->data;
        if (c->size > 3 && s[0] == '/' && s[1] == '/') {
            const char *e = s;
            while (e < s + c->size && *e != '\n') e++;
            const char *dash = s;
            while (dash < e - 2 && !(dash[0] == ' ' && dash[1] == '-' && dash[2] == ' ')) dash++;
            const char *from = dash < e - 2 ? dash + 3 : s + 3;
            int len = MIN((int)(e - from), (int)sizeof it->desc - 1);
            if (len > 0) memcpy(it->desc, from, len);
        }
        if (folder) c = folder;                  // carry on with the folder's neighbours
    }
    }
}

static void default_icon(Canvas *c, int x, int y, Item *it) {
    // a cartridge with the first letter on it
    u32 h = 0;
    for (const char *p = it->name; *p; p++) h = h * 31 + (u8)*p;
    int col = 9 + h % 6;
    g_rect(c, x + 4, y, 24, 32, col);
    g_rect(c, x + 8, y + 4, 16, 14, C_WHITE);
    g_rect(c, x + 6, y + 26, 20, 4, C_DKGRAY);
    g_char_big(c, x + 8, y + 3, (u8)toupper(it->name[0]), col, 2);
}

static void render(Menu *m) {
    Canvas *c = &m->win->canvas;
    g_clear(c, C_WHITE);
    // tab strip
    int x = 0;
    for (int i = 0; i < NTABS; i++) {
        char t[24];
        snprintf(t, sizeof t, " %d %s ", i + 1, tab_names[i]);
        int w = (int)strlen(t) * 8;
        bool cur = i == m->tab;
        g_rect(c, x, 0, w, 12, cur ? tab_cols[i] : GRAY(20));
        g_text(c, x, 2, t, cur ? C_WHITE : tab_cols[i], -1);
        if (cur) g_rect(c, x, 12, w, 2, tab_cols[i]);
        x += w + 2;
    }
    g_hline(c, 0, c->w - 1, 14, tab_cols[m->tab]);
    if (!m->n) {
        g_text(c, 16, STRIP + 20, m->tab == IMG_TAB ? "no pictures yet - put some in /Images" : "nothing here yet - save a .cl program in this folder", C_DKGRAY, -1);
    }
    // icons
    int bob = (g_ticks / 250) % 2;
    for (int k = 0; k < COLS * ROWS; k++) {
        int i = m->scroll * COLS + k;
        if (i >= m->n) break;
        Item *it = &m->items[i];
        int cx = 4 + (k % COLS) * CELL_W, cy = STRIP + (k / COLS) * CELL_H;
        bool sel = i == m->sel, hov = i == m->hover;
        if (sel) {
            g_rect(c, cx + 2, cy + 2, CELL_W - 4, CELL_H - 4, GRAY(21));
            // double-line selection box, text-mode style
            g_char(c, cx, cy, 0xC9, tab_cols[m->tab], -1);
            g_char(c, cx + CELL_W - 8, cy, 0xBB, tab_cols[m->tab], -1);
            g_char(c, cx, cy + CELL_H - 8, 0xC8, tab_cols[m->tab], -1);
            g_char(c, cx + CELL_W - 8, cy + CELL_H - 8, 0xBC, tab_cols[m->tab], -1);
        } else if (hov) {
            g_box(c, cx + 2, cy + 2, CELL_W - 4, CELL_H - 4, GRAY(18));
        }
        int ix = cx + CELL_W / 2 - 16, iy = cy + 8 - (sel ? bob : 0);
        if (it->is_img) {
            g_rect(c, ix - 1, iy - 1, 34, 34, sel ? C_BLACK : GRAY(19));
            g_rect(c, ix, iy, 32, 32, C_WHITE);
            if (it->thumb >= 0) {
                Thumb *t = &thumbs[it->thumb];
                Canvas pic = { t->px, t->tw, t->th, 0, 0, t->tw, t->th, false };
                g_blit(c, ix + (32 - t->tw) / 2, iy + (32 - t->th) / 2, &pic);
            } else g_text(c, ix + 4, iy + 12, it->thumb == -2 ? " ? " : "...", C_DKGRAY, -1);
        } else if (it->has_icon) {
            g_rect(c, ix - 1, iy - 1, 34, 34, sel ? C_BLACK : GRAY(19));
            g_rect(c, ix, iy, 32, 32, C_WHITE);
            g_icon(c, ix, iy, it->icon, 2);
        } else {
            default_icon(c, ix, iy, it);
        }
        int nw = (int)strlen(it->name) * 8;
        int nx = cx + CELL_W / 2 - nw / 2;
        if (sel) g_rect(c, nx - 2, cy + 44, nw + 4, 10, tab_cols[m->tab]);
        g_text(c, nx, cy + 45, it->name, sel ? C_WHITE : C_BLUE, -1);
    }
    // scroll hints
    int rows_total = (m->n + COLS - 1) / COLS;
    if (m->scroll > 0) g_char(c, c->w - 10, STRIP, 0x1E, C_RED, -1);
    if (m->scroll + ROWS < rows_total) g_char(c, c->w - 10, STRIP + CELL_H * ROWS - 10, 0x1F, C_RED, -1);
    // description panel
    int py = c->h - PANEL;
    g_rect(c, 0, py, c->w, PANEL, C_BLUE);
    if (m->n) {
        Item *it = &m->items[m->sel];
        g_text_big(c, 6, py + 4, it->name, C_YELLOW, 2);
        char d[128];
        if (it->is_img && it->thumb >= 0) {
            Thumb *t = &thumbs[it->thumb];
            snprintf(d, sizeof d, "%s %dx%d   PrintImg(%s%s);", t->type, t->w, t->h, it->name, strrchr(it->path, '.'));
        } else strlcpy(d, it->desc, sizeof d);
        g_textn(c, 6, py + 22, d, c->w / 8 - 2, C_WHITE, -1);
        g_text(c, 6, py + 32, it->is_img ? "Enter/click open  (then F = full screen)" : "Enter/click play  E edit  Esc close", C_LTCYAN, -1);
    }
    char cnt[24];
    snprintf(cnt, sizeof cnt, "%d item%s", m->n, m->n == 1 ? "" : "s");
    g_text(c, c->w - (int)strlen(cnt) * 8 - 6, py + 4, cnt, C_LTCYAN, -1);
}

static void keep_visible(Menu *m) {
    int row = m->sel / COLS;
    if (row < m->scroll) m->scroll = row;
    if (row >= m->scroll + ROWS) m->scroll = row - ROWS + 1;
}

static void launch(Menu *m) {
    if (!m->n) return;
    if (m->items[m->sel].is_img) { image_open(m->items[m->sel].path); return; }
    run_program(m->items[m->sel].path, NULL, NULL);
    sound_beep(1320, 40);
}

static int item_at(Menu *m, int x, int y) {
    if (y < STRIP || y >= STRIP + CELL_H * ROWS || x < 4) return -1;
    int k = ((y - STRIP) / CELL_H) * COLS + (x - 4) / CELL_W;
    if ((x - 4) / CELL_W >= COLS) return -1;
    int i = m->scroll * COLS + k;
    return i < m->n ? i : -1;
}

static void set_tab(Menu *m, int t) {
    m->tab = (t + NTABS) % NTABS;
    scan(m);
}

static void menu_task(void *arg) {
    Menu *m = kcalloc(sizeof *m);
    m->tab = (int)(i64)arg;
    m->hover = -1;
    m->win = win_create(g_cur, "Games", -1, -1, MW, MH, WF_CLOSE_EV);
    if (!m->win) return;
    strlcpy(m->win->tab_name, "", sizeof m->win->tab_name);
    win_focus(m->win);
    scan(m);
    int last_bob = -1;
    for (;;) {
        Event ev;
        bool any = false;
        while (win_poll(m->win, &ev)) {
            any = true;
            switch (ev.type) {
            case EV_CLOSE:
                return;
            case EV_KEY: {
                int k = ev.key;
                if (k == KEY_ESC) return;
                if (k == KEY_TAB) set_tab(m, m->tab + ((ev.mods & MOD_SHIFT) ? -1 : 1));
                else if (k >= '1' && k < '1' + NTABS) set_tab(m, k - '1');
                else if (k == KEY_LEFT && (ev.mods & MOD_CTRL)) set_tab(m, m->tab - 1);
                else if (k == KEY_RIGHT && (ev.mods & MOD_CTRL)) set_tab(m, m->tab + 1);
                else if (k == KEY_LEFT && m->sel > 0) m->sel--;
                else if (k == KEY_RIGHT && m->sel + 1 < m->n) m->sel++;
                else if (k == KEY_UP && m->sel >= COLS) m->sel -= COLS;
                else if (k == KEY_DOWN && m->sel + COLS < m->n) m->sel += COLS;
                else if (k == KEY_ENTER || k == ' ') launch(m);
                else if ((k == 'e' || k == 'E') && m->n && !m->items[m->sel].is_img) edit_open(m->items[m->sel].path);
                keep_visible(m);
                break;
            }
            case EV_MMOVE:
                m->hover = item_at(m, ev.x, ev.y);
                break;
            case EV_MDOWN: {
                if (ev.y < 14) {
                    int x = 0;
                    for (int i = 0; i < NTABS; i++) {
                        int w = ((int)strlen(tab_names[i]) + 4) * 8;
                        if (ev.x >= x && ev.x < x + w) set_tab(m, i);
                        x += w + 2;
                    }
                    break;
                }
                int i = item_at(m, ev.x, ev.y);
                if (i >= 0) {
                    m->sel = i;
                    if (ev.key == 1) launch(m);
                    else if (ev.key == 2 && !m->items[i].is_img) edit_open(m->items[i].path);
                }
                break;
            }
            case EV_WHEEL: {
                int rows_total = (m->n + COLS - 1) / COLS;
                m->scroll = CLAMP(m->scroll - ev.wheel, 0, MAX(0, rows_total - ROWS));
                break;
            }
            }
        }
        for (int i = 0; i < m->n; i++)
            if (m->items[i].is_img && m->items[i].thumb == -1) {
                m->items[i].thumb = thumb_make(m->items[i].path);
                any = true;
                break;
            }
        int bob = (int)(g_ticks / 250) % 2;
        if (any || bob != last_bob) {
            last_bob = bob;
            render(m);
        }
        task_sleep(any ? 10 : 60);
    }
}

void games_open(int tab) {
    Window *w = win_find_named("Games");
    if (w) {
        win_focus(w);
        Event e = { EV_KEY, 0, (u16)('1' + tab), 0, 0, 0 };
        win_push(w, &e);
        return;
    }
    task_create("Games", menu_task, (void *)(i64)tab, NULL, 128 * 1024);
}
