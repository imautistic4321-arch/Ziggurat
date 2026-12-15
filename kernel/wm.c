// wm.c - the window manager, TempleOS style: no desktop, every program is a
// tab. The top line is packed with status, the second line holds the tabs,
// the active tab fills the screen (or sits centered if it has a fixed size),
// and a ticker runs along the bottom. Everything sits on the 8x8 text grid.
#include "kernel.h"

#define MAX_WINS 64

#define CH_TL 0xC9
#define CH_TR 0xBB
#define CH_BL 0xC8
#define CH_BR 0xBC
#define CH_H  0xCD
#define CH_V  0xBA
#define CH_BLOCK 0xDB
#define CH_SHADE 0xB0

#define AREA_Y BAR_H
#define AREA_H (SCR_H - BAR_H - TICK_H)

static Window *wins[MAX_WINS];      // creation order = tab order
static int nwins;
static Window *active;
static int next_win_id = 1;
static u8 frame[SCR_W * SCR_H];
static Canvas scr = { frame, SCR_W, SCR_H, 0, 0, SCR_W, SCR_H, false };
static u8 back_px[SCR_W * SCR_H];
static Canvas back = { back_px, SCR_W, SCR_H, 0, 0, SCR_W, SCR_H, false };
static volatile bool dirty = true;
int g_cur_ws;

static Window *capture;
static Window *zord[MAX_WINS];      // back to front
static int nz;
static Window *drag_win;           // window being moved or resized
static int drag_mode, drag_dx, drag_dy;   // 1 move, 2 resize
static Window *last_title_win;
static u64 last_title_tick;
static int cpu_pct;

// ------------------------------------------------------------------ look and feel
// shadows darken what is under them: a palette index -> the index of that color at 55%
static u8 darken[256];
static u32 darken_sum;
static bool anim_on;                 // something is moving: keep redrawing

static void build_darken(void) {
    u32 sum = 0;
    for (int i = 0; i < 256; i++) sum = sum * 31 + g_palette[i];
    if (sum == darken_sum) return;
    darken_sum = sum;
    for (int i = 0; i < 256; i++) {
        u32 c = g_palette[i];
        darken[i] = (u8)gfx_rgb(((c >> 16) & 255) * 55 / 100, ((c >> 8) & 255) * 55 / 100, (c & 255) * 55 / 100);
    }
}

static void shade(Canvas *c, int x, int y, int w, int h) {
    int x0 = MAX(x, 0), y0 = MAX(y, 0), x1 = MIN(x + w, c->w), y1 = MIN(y + h, c->h);
    for (int yy = y0; yy < y1; yy++) {
        u8 *row = c->px + yy * c->w;
        for (int xx = x0; xx < x1; xx++) row[xx] = darken[row[xx]];
    }
}

// windows grow out of their middle when they open and shrink back when they close
typedef struct { int x0, y0, w0, h0, x1, y1, w1, h1; u64 t0; bool on; } Zoom;
static Zoom zooms[4];
#define ZOOM_MS 170

static void zoom_start(int x0, int y0, int w0, int h0, int x1, int y1, int w1, int h1) {
    Zoom *z = &zooms[0];
    for (int i = 0; i < 4; i++) if (!zooms[i].on || zooms[i].t0 < z->t0) { z = &zooms[i]; if (!z->on) break; }
    *z = (Zoom){ x0, y0, w0, h0, x1, y1, w1, h1, g_ticks, true };
    anim_on = true;
}

static void zoom_window(Window *w, bool opening) {
    if (w->fullscreen) return;
    int ox = w->x - FRAME, oy = w->y - FRAME, ow = w->w + 2 * FRAME, oh = w->h + 2 * FRAME;
    int cx = ox + ow / 2 - 12, cy = oy + oh / 2 - 8;
    if (opening) zoom_start(cx, cy, 24, 16, ox, oy, ow, oh);
    else zoom_start(ox, oy, ow, oh, cx, cy, 24, 16);
}

static void draw_zooms(Canvas *c) {
    for (int i = 0; i < 4; i++) {
        Zoom *z = &zooms[i];
        if (!z->on) continue;
        int t = (int)((g_ticks - z->t0) * 1000 / ZOOM_MS);
        if (t >= 1000) { z->on = false; continue; }
        anim_on = true;
        for (int k = 0; k < 3; k++) {
            int f = t - k * 140;
            if (f < 0) continue;
            f = 1000 - (1000 - f) * (1000 - f) / 1000;   // ease out
            int x = z->x0 + (z->x1 - z->x0) * f / 1000, y = z->y0 + (z->y1 - z->y0) * f / 1000;
            int w = z->w0 + (z->w1 - z->w0) * f / 1000, h = z->h0 + (z->h1 - z->h0) * f / 1000;
            g_box(c, x, y, w, h, k == 0 ? C_YELLOW : k == 1 ? C_WHITE : C_LTGRAY);
        }
    }
}

// a short message at the top of the screen
static char toast_msg[96];
static u64 toast_until;

void wm_toast(const char *msg) {
    strlcpy(toast_msg, msg, sizeof toast_msg);
    toast_until = g_ticks + 2000;
    dirty = true;
}

static void draw_toast(Canvas *c) {
    if (g_ticks >= toast_until) return;
    int w = (int)strlen(toast_msg) * 8 + 28, h = 20;
    int x = (SCR_W - w) / 2, y = BAR_H + 12;
    u64 left = toast_until - g_ticks, age = 2000 - left;
    if (age < 120) y -= (int)(120 - age) / 6;          // slides down a little as it appears
    shade(c, x + 5, y + 5, w, h);
    g_rect(c, x, y, w, h, C_BLUE);
    g_box(c, x, y, w, h, C_YELLOW);
    g_box(c, x + 2, y + 2, w - 4, h - 4, C_LTBLUE);
    g_char(c, x + 8, y + 6, 0x04, C_YELLOW, -1);
    g_text(c, x + 20, y + 6, toast_msg, C_WHITE, -1);
    anim_on = true;
}
static u64 cpu_last_tsc, cpu_last_idle, cpu_last_tick;
static int last_sec = -1;
static int ticker_pos = -1;

// launcher dropdown
#define MENU_MAX 48
typedef struct { char label[40]; char path[160]; int kind; } MenuItem;   // 0 header, 1 run, 2 builtin
static MenuItem menu[MENU_MAX];
static int menu_n;
static bool menu_open;
static int menu_x = 0, menu_y = 8, menu_w = 184, menu_hover = -1;

static const char *ticker_tips[] = {
    "ZIGGURAT x64 :: everything runs in ring 0 :: the terminal compiles Clay to machine code as you type",
    "every program is a tab :: Ctrl+Tab or Alt+Tab switches, Alt+1..9 jumps, Ctrl+W closes",
    "Ctrl+T in a terminal opens another terminal tab",
    "write C, C++ or assembly: edit hello.c, edit hello.cpp, edit hello.asm, then F5",
    "browse the web: type web in a terminal, search goes to DuckDuckGo",
    "Ctrl+C stops whatever is running in the focused tab",
    "your files live in /Home and survive rebuilds",
    "add a //@ icon to your own game and it shows up in the Games menu (see man clay)",
    "Help; lists every built-in function, Help(\"Line\") explains one",
    "press DEL while the BIOS screen is up to change settings",
    "new: Dread, Racer, Swarm, Rocks, Glide, Merge and Crates are in [GAMES]",
    "play the Piano app with your keyboard: A S D F G H J K, R records, P plays back",
    "the Music app has 8 songs now: press A to hear them all",
    "close every tab to watch what the CPU is doing right now",
    "try run fireworks, run fire or run rain",
    "drag a window's title to move it, drag its yellow corner to resize, double-click to maximize",
    "learn Clay with Kiln: press [LEARN] or type learn. Lessons, code challenges, quizzes, XP and streaks",
    "Kiln checks your code as you go: F5 runs it, F2 gives a hint, F3 shows the solution",
    "pictures: the IMAGES tab in [GAMES], or type PrintImg(dog_grin.jpg); in a terminal",
    "Alt+Shift swaps keyboard layouts: click the layout code in the tab line to pick from 13",
    "hold Alt and tap Tab to switch windows, PrtSc saves a screenshot, click the clock for a calendar",
};
static const char *oracle_words[] = {
    "brick", "river", "spark", "lantern", "orbit", "copper", "stair", "signal", "garden", "ember",
    "pixel", "harbor", "thunder", "mirror", "compass", "anchor", "comet", "forge", "tower", "echo",
    "marble", "rune", "quartz", "falcon", "meadow", "cipher", "canyon", "glacier", "temple", "loom",
    "kettle", "beacon", "prism", "violet", "silver", "monolith", "harp", "nectar", "basalt", "sable",
};
static char ticker_text[1024];
static int ticker_len;

void wm_dirty(void) { dirty = true; }

Window *win_focused(void) { return active; }

void wm_center(int *x, int *y, int w, int h) {
    *x = MAX(8, (SCR_W - w) / 2);
    *y = AREA_Y + MAX(8, (AREA_H - h) / 2);
}

bool win_valid(Window *w) {
    for (int i = 0; i < nwins; i++) if (wins[i] == w) return true;
    return false;
}

Window *win_find_named(const char *task_name) {
    for (int i = nwins - 1; i >= 0; i--)
        if (wins[i]->owner && !strcmp(wins[i]->owner->name, task_name)) return wins[i];
    return NULL;
}

// ------------------------------------------------------------------ geometry

static void realloc_canvas(Window *w, int cw, int ch) {
    if (cw == w->w && ch == w->h) return;
    Canvas nc;
    if (!canvas_init(&nc, cw, ch, true)) return;
    Canvas old = w->canvas;
    for (int y = 0; y < MIN(ch, old.h); y++) memcpy(nc.px + y * cw, old.px + y * old.w, MIN(cw, old.w));
    w->canvas = nc;
    canvas_free(&old);
    if (w->front.px) {
        canvas_free(&w->front);
        canvas_init(&w->front, cw, ch, true);
        memcpy(w->front.px, w->canvas.px, (usize)cw * ch);
    }
    w->w = cw;
    w->h = ch;
    if (w->term) term_resized(w->term);
    Event e = { EV_RESIZE, 0, 0, (i16)cw, (i16)ch, 0 };
    win_push(w, &e);
}

static void z_remove(Window *w) {
    for (int i = 0; i < nz; i++)
        if (zord[i] == w) { for (int k = i; k < nz - 1; k++) zord[k] = zord[k + 1]; nz--; return; }
}
static void z_top(Window *w) { z_remove(w); zord[nz++] = w; }

// keep at least the title bar on screen
static void clamp_pos(Window *w) {
    if (w->fullscreen) { w->x = w->y = 0; return; }
    w->x = CLAMP(w->x, 48 - w->w - FRAME, SCR_W - 48);
    w->y = CLAMP(w->y, AREA_Y + FRAME, SCR_H - TICK_H - 2 * FRAME);
}

// new windows: resizable ones get three quarters of the screen, all of them are
// centered and cascaded a little so they don't stack exactly
static void place(Window *w) {
    static int cascade;
    int k = cascade++ % 6;
    if (w->flags & WF_RESIZABLE)
        realloc_canvas(w, ((SCR_W - 2 * FRAME) * 3 / 4) & ~7, ((AREA_H - 2 * FRAME) * 3 / 4) & ~7);
    wm_center(&w->x, &w->y, w->w, w->h);
    w->x += (k - 2) * 16;
    w->y += (k - 2) * 12;
    clamp_pos(w);
    dirty = true;
}

static void layout(Window *w) {
    if (w->maximized && (w->flags & WF_RESIZABLE)) {
        realloc_canvas(w, SCR_W - 2 * FRAME, AREA_H - 2 * FRAME);
        w->x = FRAME;
        w->y = AREA_Y + FRAME;
    } else clamp_pos(w);
    dirty = true;
}

static void toggle_max(Window *w) {
    if (!w || w->fullscreen) return;
    if (!w->maximized) {
        w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
        w->maximized = true;
        if (w->flags & WF_RESIZABLE) layout(w);
        else { wm_center(&w->x, &w->y, w->w, w->h); dirty = true; }
    } else {
        w->maximized = false;
        if (w->flags & WF_RESIZABLE) realloc_canvas(w, w->rw, w->rh);
        w->x = w->rx; w->y = w->ry;
        layout(w);
    }
}

void win_resize(Window *w, int cw, int ch) {
    if (!(w->flags & WF_RESIZABLE) && cw >= SCR_W && ch >= SCR_H) {
        // a program that wants the whole screen gets it (Alt+Tab or Ctrl+Alt+T still work)
        realloc_canvas(w, SCR_W, SCR_H);
        w->fullscreen = true;
        w->maximized = false;
        w->x = w->y = 0;
        dirty = true;
        return;
    }
    w->fullscreen = false;
    cw = CLAMP(cw, 16, SCR_W - 2 * FRAME);
    ch = CLAMP(ch, 8, AREA_H - 2 * FRAME);
    realloc_canvas(w, cw, ch);
    if (!(w->flags & WF_RESIZABLE)) wm_center(&w->x, &w->y, w->w, w->h);   // a program sizing its window
    layout(w);
}

// ------------------------------------------------------------------ windows

void win_focus(Window *w) {
    if (!w || !win_valid(w)) return;
    active = w;
    w->flags &= ~WF_HIDDEN;
    z_top(w);
    w->canvas.dirty = true;
    if (w->term) w->term->dirty = true;
    dirty = true;
}

void win_tab_join(Window *base, Window *w) {
    (void)base;
    win_focus(w);
}

Window *win_create(Task *owner, const char *title, int x, int y, int w, int h, int flags) {
    (void)x;
    (void)y;
    if (nwins >= MAX_WINS) return NULL;
    w = CLAMP(w, 16, SCR_W - 2 * FRAME);
    h = CLAMP(h, 8, AREA_H - 2 * FRAME);
    Window *win = kcalloc_sys(sizeof *win);
    if (!win) return NULL;
    if (!canvas_init(&win->canvas, w, h, true)) {
        kfree(win);
        return NULL;
    }
    win->id = next_win_id++;
    strlcpy(win->title, title, sizeof win->title);
    win->w = w;
    win->h = h;
    win->flags = flags;
    win->owner = owner;
    win->min_w = 16;
    win->min_h = 8;
    if (owner && !owner->win) owner->win = win;
    wins[nwins++] = win;
    place(win);
    active = win;
    z_top(win);
    zoom_window(win, true);
    dirty = true;
    return win;
}

void win_close(Window *w) {
    if (!w) return;
    int i = 0;
    while (i < nwins && wins[i] != w) i++;
    if (i == nwins) return;
    if (!(w->flags & WF_HIDDEN)) zoom_window(w, false);
    for (int k = i; k < nwins - 1; k++) wins[k] = wins[k + 1];
    nwins--;
    z_remove(w);
    if (drag_win == w) { drag_win = NULL; drag_mode = 0; }
    if (active == w) {
        active = NULL;
        for (int k = nz - 1; k >= 0; k--) if (!(zord[k]->flags & WF_HIDDEN)) { active = zord[k]; break; }
        if (active) win_focus(active);
    }
    if (capture == w) capture = NULL;
    if (w->owner && w->owner->win == w) w->owner->win = NULL;
    if (w->owner && w->owner->gwin == w) w->owner->gwin = NULL;
    if (w->term) term_free(w->term);
    canvas_free(&w->canvas);
    if (w->front.px) canvas_free(&w->front);
    kfree(w);
    dirty = true;
}

void win_set_title(Window *w, const char *title) {
    if (strcmp(w->title, title)) {
        strlcpy(w->title, title, sizeof w->title);
        dirty = true;
    }
}

void win_push(Window *w, const Event *e) {
    int n = (w->qh + 1) % WIN_QSIZE;
    if (n == w->qt) return;
    w->q[w->qh] = *e;
    w->qh = n;
    if (w->owner && w->owner->state == TS_SLEEP) w->owner->state = TS_READY;
}

bool win_poll(Window *w, Event *e) {
    if (w->qt == w->qh) return false;
    *e = w->q[w->qt];
    w->qt = (w->qt + 1) % WIN_QSIZE;
    return true;
}

void win_flip(Window *w) {
    if (!w->front.px) {
        if (!canvas_init(&w->front, w->w, w->h, true)) return;
    }
    if (w->front.w != w->w || w->front.h != w->h) return;
    memcpy(w->front.px, w->canvas.px, (usize)w->w * w->h);
    w->front.dirty = true;
    w->flags |= WF_FLIPPED;
}

static int index_of(Window *w) {
    for (int i = 0; i < nwins; i++) if (wins[i] == w) return i;
    return -1;
}

static void next_tab(int dir) {
    if (!nwins) return;
    int i = index_of(active);
    win_focus(wins[(i + dir + nwins) % nwins]);
}

static void request_close(Window *w) {
    if (!w) return;
    if (w->flags & WF_CLOSE_EV) {
        Event e = { EV_CLOSE, 0, 0, 0, 0, 0 };
        win_push(w, &e);
    } else if (w->owner) {
        task_kill(w->owner->id);
    }
}

// ------------------------------------------------------------------ launcher dropdown

static void menu_add(int kind, const char *label, const char *path) {
    if (menu_n >= MENU_MAX) return;
    MenuItem *m = &menu[menu_n++];
    m->kind = kind;
    strlcpy(m->label, label, sizeof m->label);
    strlcpy(m->path, path ? path : "", sizeof m->path);
}

static void menu_add_dir(const char *dir, const char *header) {
    FsNode *d = fs_lookup("/", dir);
    if (!d || !d->dir) return;
    bool any = false;
    for (FsNode *c = d->child; c; c = c->next) {
        if (c->dir || !str_ends_with(c->name, ".cl")) continue;
        if (!any) menu_add(0, header, NULL);
        any = true;
        char label[40], path[160];
        strlcpy(label, c->name, sizeof label);
        label[strlen(label) - 3] = 0;
        snprintf(path, sizeof path, "%s/%s", dir, c->name);
        menu_add(1, label, path);
    }
}

static void menu_build(void) {
    menu_n = 0;
    menu_x = 0;
    menu_y = 8;
    menu_w = 184;
    menu_add(0, "SYSTEM", NULL);
    menu_add(2, "Terminal", "term");
    menu_add(2, "Editor", "edit");
    menu_add(2, "Web browser", "web");
    menu_add(2, "Game menu", "games");
    menu_add(2, "Guide", "docs");
    menu_add_dir("/Apps", "APPS");
    menu_add_dir("/Games", "GAMES");
    menu_add_dir("/Demos", "DEMOS");
    menu_add(0, "", NULL);
    menu_add(2, "Restart", "reboot");
    menu_add(2, "Shut down", "off");
}

// the keyboard indicator's menu: every layout, the current one ticked
static void menu_build_kbd(int x) {
    menu_n = 0;
    menu_w = 216;
    menu_x = CLAMP(x, 0, SCR_W - menu_w);
    menu_y = BAR_H;
    menu_add(0, "KEYBOARD   Alt+Shift swaps", NULL);
    for (int i = 0; i < kbd_count(); i++) {
        char label[40], idx[8];
        snprintf(label, sizeof label, "%c %-8s%s", i == kbd_current() ? 0xFB : ' ', kbd_code(i), kbd_name(i));
        snprintf(idx, sizeof idx, "%d", i);
        menu_add(3, label, idx);
    }
}

static int menu_item_at(int mx, int my) {
    if (mx < menu_x || mx >= menu_x + menu_w) return -1;
    int i = (my - menu_y - 4) / 9;
    if (my < menu_y + 4 || i < 0 || i >= menu_n) return -1;
    return menu[i].kind ? i : -1;
}

static void run_action(const char *a) {
    if (!strcmp(a, "term")) shell_open("/Home");
    else if (!strcmp(a, "edit")) edit_open_new_window(NULL);
    else if (!strcmp(a, "games")) games_open(0);
    else if (!strcmp(a, "web")) browser_open(NULL);
    else if (!strcmp(a, "docs")) viewer_open("/Docs/Guide.txt");
    else if (!strcmp(a, "reboot")) { if (g_fs_dirty) fs_sync(); reboot(); }
    else if (!strcmp(a, "off")) { if (g_fs_dirty) fs_sync(); poweroff(); }
    else if (a[0] == '/') run_program(a, NULL, NULL);
}

static void menu_activate(int i) {
    menu_open = false;
    dirty = true;
    MenuItem *m = &menu[i];
    if (m->kind == 1) run_program(m->path, NULL, NULL);
    else if (m->kind == 3) kbd_select((int)strtoll(m->path, NULL, 10));
    else run_action(m->path);
}

static void draw_menu(void) {
    int h = menu_n * 9 + 8;
    shade(&scr, menu_x + 5, menu_y + 5, menu_w, h);
    g_rect(&scr, menu_x, menu_y, menu_w, h, C_WHITE);
    g_box(&scr, menu_x, menu_y, menu_w, h, C_BLUE);
    g_box(&scr, menu_x + 2, menu_y + 2, menu_w - 4, h - 4, C_BLUE);
    for (int i = 0; i < menu_n; i++) {
        int y = menu_y + 4 + i * 9;
        MenuItem *m = &menu[i];
        if (m->kind == 0) {
            if (m->label[0]) g_text(&scr, menu_x + 6, y + 1, m->label, C_RED, -1);
            else g_hline(&scr, menu_x + 6, menu_x + menu_w - 7, y + 4, C_BLUE);
            continue;
        }
        bool hot = i == menu_hover;
        if (hot) g_rect(&scr, menu_x + 4, y, menu_w - 8, 9, C_BLUE);
        g_char(&scr, menu_x + 8, y + 1, 0x10, hot ? C_YELLOW : C_LTBLUE, -1);
        g_text(&scr, menu_x + 20, y + 1, m->label, hot ? C_WHITE : C_BLUE, -1);
    }
}

// ------------------------------------------------------------------ drawing

static const char *cursor_art[12] = {
    "X       ",
    "XX      ",
    "X.X     ",
    "X..X    ",
    "X...X   ",
    "X....X  ",
    "X.....X ",
    "X..XXXXX",
    "X.X     ",
    "XX      ",
    "X       ",
    "        ",
};

static void draw_cursor(int mx, int my) {
    for (int r = 0; r < 12; r++)                      // a soft shadow first
        for (int k = 0; k < 8; k++)
            if (cursor_art[r][k] != ' ') shade(&scr, mx + k + 2, my + r + 2, 1, 1);
    for (int r = 0; r < 12; r++)
        for (int k = 0; k < 8; k++) {
            char ch = cursor_art[r][k];
            if (ch == 'X') g_pixel(&scr, mx + k, my + r, C_BLACK);
            else if (ch == '.') g_pixel(&scr, mx + k, my + r, C_YELLOW);
        }
}

static void build_backdrop(void) {
    static const int cols[4] = { C_WHITE, 23, 250, C_BLACK };
    int bg = cols[CLAMP(g_settings.desk_color, 0, 3)];
    bool dark = g_settings.desk_color == 1 || g_settings.desk_color == 3;
    g_clear(&back, bg);
    int dot = dark ? 237 : (g_settings.desk_color == 2 ? 246 : 251);
    for (int y = AREA_Y; y < SCR_H; y += 8)
        for (int x = 0; x < SCR_W; x += 8) g_pixel(&back, x, y, dot);
    g_logo(&back, SCR_W - 16 * 3 - 10, SCR_H - TICK_H - 12 * 3 - 10, 3);
}

static void border(int ox, int oy, int ow, int oh, int col) {
    int bg = C_WHITE;
    for (int x = ox + 8; x < ox + ow - 8; x += 8) {
        g_char(&scr, x, oy, CH_H, col, bg);
        g_char(&scr, x, oy + oh - 8, CH_H, col, bg);
    }
    for (int y = oy + 8; y < oy + oh - 8; y += 8) {
        g_char(&scr, ox, y, CH_V, col, bg);
        g_char(&scr, ox + ow - 8, y, CH_V, col, bg);
    }
    g_char(&scr, ox, oy, CH_TL, col, bg);
    g_char(&scr, ox + ow - 8, oy, CH_TR, col, bg);
    g_char(&scr, ox, oy + oh - 8, CH_BL, col, bg);
    g_char(&scr, ox + ow - 8, oy + oh - 8, CH_BR, col, bg);
}


static void minimize(Window *w) {
    if (!w) return;
    w->flags |= WF_HIDDEN;
    if (active == w) {
        active = NULL;
        for (int k = nz - 1; k >= 0; k--) if (!(zord[k]->flags & WF_HIDDEN)) { active = zord[k]; break; }
    }
    dirty = true;
}

static bool any_visible(void) {
    for (int k = 0; k < nz; k++) if (!(zord[k]->flags & WF_HIDDEN)) return true;
    return false;
}

static void draw_window(Window *w, bool focused) {
    int ox = w->x - FRAME, oy = w->y - FRAME, ow = w->w + 2 * FRAME, oh = w->h + 2 * FRAME;
    int col = focused ? C_BLUE : C_DKGRAY;
    if (!w->fullscreen) {                            // a shadow to the right and below
        int d = focused ? 6 : 4;
        shade(&scr, ox + ow, oy + d, d, oh);
        shade(&scr, ox + d, oy + oh, ow, d);
    }
    g_rect(&scr, ox, oy, ow, oh, C_WHITE);
    border(ox, oy, ow, oh, col);
    char t[80];
    snprintf(t, sizeof t, " %s ", w->title);
    int maxc = (ow - 72) / 8;
    if (maxc > 0) g_textn(&scr, ox + 16, oy, t, maxc, C_WHITE, col);
    // minimize, maximize, close
    g_char(&scr, ox + ow - 48, oy, '_', C_WHITE, col);
    g_char(&scr, ox + ow - 32, oy, w->maximized ? 0x12 : 0xFE, C_WHITE, col);
    g_char(&scr, ox + ow - 16, oy, 'X', C_WHITE, C_RED);
    if (w->flags & WF_RESIZABLE) g_char(&scr, ox + ow - 8, oy + oh - 8, 0xDB, focused ? C_YELLOW : C_LTGRAY, col);
    Canvas *src = (w->flags & WF_FLIPPED) && w->front.px ? &w->front : &w->canvas;
    canvas_clip(&scr, w->x, w->y, w->w, w->h);
    g_blit(&scr, w->x, w->y, src);
    canvas_unclip(&scr);
    if (w->term) {
        Term *tm = w->term;
        int span = w->h - 16;
        if (tm->nlines > tm->rows && span > 8) {
            int maxs = tm->nlines - tm->rows;
            int pos = (maxs - tm->scroll) * (span - 8) / maxs;
            g_char(&scr, ox + ow - 8, w->y, 0x1E, col, C_WHITE);
            g_char(&scr, ox + ow - 8, w->y + w->h - 8, 0x1F, col, C_WHITE);
            g_char(&scr, ox + ow - 8, w->y + 8 + pos, CH_BLOCK, col, C_WHITE);
        }
    }
    src->dirty = false;
    w->canvas.dirty = false;
}

// the desktop background is the live activity view: drawn into its own canvas a few
// times a second, then copied behind the windows on every frame
static u8 act_px[SCR_W * SCR_H];
static Canvas act_cv = { act_px, SCR_W, SCR_H, 0, 0, SCR_W, SCR_H, false };
static bool act_stale = true;

static void draw_windows(void) {
    if (act_stale) {
        activity_draw(&act_cv, AREA_Y, AREA_H);   // what the machine is doing right now
        act_stale = false;
    }
    memcpy(scr.px + AREA_Y * SCR_W, act_px + AREA_Y * SCR_W, (usize)AREA_H * SCR_W);
    for (int k = 0; k < nz; k++)
        if (!(zord[k]->flags & WF_HIDDEN)) draw_window(zord[k], zord[k] == active);
}

static int put(int x, int y, const char *s, int fg, int bg) {
    return g_text(&scr, x, y, s, fg, bg);
}

static int tab_x[MAX_WINS], tab_w[MAX_WINS];
static int ntabs;
static int btn_web_x, btn_games_x, btn_term_x, btn_learn_x, btn_kbd_x;

static void draw_bars(void) {
    DateTime dt;
    rtc_now(&dt);
    last_sec = dt.sec;
    // ---- line 0: menu, clock, CPU, memory, disk
    g_rect(&scr, 0, 0, SCR_W, 8, C_BLUE);
    int x = 0;
    x = put(x, 0, "\xF0", C_YELLOW, menu_open ? C_RED : C_BLUE);
    x = put(x, 0, "ZIGGURAT", C_YELLOW, C_BLUE);
    x = put(x, 0, "\xB3", C_LTBLUE, C_BLUE);
    static const char *wd[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const char *mon[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    static const int tt[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    int yy = dt.year - (dt.month < 3);
    int dow = (yy + yy / 4 - yy / 100 + yy / 400 + tt[(dt.month - 1) % 12] + dt.day) % 7;
    char s[48];
    int hour = dt.hour;
    if (g_settings.clock24) snprintf(s, sizeof s, "%02d:%02d:%02d", hour, dt.min, dt.sec);
    else snprintf(s, sizeof s, "%2d:%02d:%02d%c", hour % 12 ? hour % 12 : 12, dt.min, dt.sec, hour < 12 ? 'a' : 'p');
    x = put(x, 0, s, C_WHITE, C_BLUE);
    snprintf(s, sizeof s, " %s %d %s %d", wd[dow], dt.day, mon[(dt.month - 1) % 12], dt.year);
    x = put(x, 0, s, C_LTCYAN, C_BLUE);
    x = put(x, 0, "\xB3", C_LTBLUE, C_BLUE);
    x = put(x, 0, "CPU", C_WHITE, C_BLUE);
    for (int i = 0; i < 8; i++) {
        bool on = cpu_pct > i * 100 / 8;
        g_char(&scr, x, 0, on ? CH_BLOCK : CH_SHADE, on ? (cpu_pct > 70 ? C_LTRED : C_LTGREEN) : C_LTBLUE, C_BLUE);
        x += 8;
    }
    snprintf(s, sizeof s, "%3d%%", cpu_pct);
    x = put(x, 0, s, C_WHITE, C_BLUE);
    x = put(x, 0, "\xB3", C_LTBLUE, C_BLUE);
    u64 total, used, blocks;
    heap_stats(&total, &used, &blocks);
    snprintf(s, sizeof s, "MEM %lluK", used >> 10);
    x = put(x, 0, s, C_WHITE, C_BLUE);
    snprintf(s, sizeof s, " TASKS %d", task_count());
    x = put(x, 0, s, C_LTCYAN, C_BLUE);
    if (g_net_up) put(x + 8, 0, "NET", C_LTGREEN, C_BLUE);
    if (g_fs_live) put(SCR_W - 32, 0, "LIVE", C_YELLOW, C_RED);
    else if (g_fs_dirty) put(SCR_W - 32, 0, "DISK", C_BLUE, C_YELLOW);
    else put(SCR_W - 32, 0, "SAVD", C_LTGREEN, C_BLUE);
    // ---- line 1: the tabs
    g_rect(&scr, 0, 8, SCR_W, 8, C_CYAN);
    btn_games_x = SCR_W - 8 * 7;
    btn_web_x = btn_games_x - 8 * 5;
    btn_term_x = btn_web_x - 8 * 6;
    btn_learn_x = btn_term_x - 8 * 7;
    char kb[16];
    snprintf(kb, sizeof kb, " %s ", kbd_code(kbd_current()));
    for (char *q = kb; *q; q++) *q = (char)toupper(*q);
    btn_kbd_x = btn_learn_x - (int)strlen(kb) * 8 - 8;
    int room = btn_kbd_x - 8;
    int per = nwins ? room / nwins : room;
    int maxch = CLAMP(per / 8 - 1, 3, 16);
    x = 0;
    ntabs = 0;
    for (int i = 0; i < nwins; i++) {
        Window *w = wins[i];
        char t[24];
        const char *name = w->tab_name[0] ? w->tab_name : w->title;
        snprintf(t, sizeof t, " %.*s", maxch - 1, name);
        int tw = (int)strlen(t) * 8 + 8;
        if (x + tw > room) break;
        bool cur = w == active;
        g_rect(&scr, x, 8, tw, 8, cur ? C_WHITE : C_CYAN);
        put(x, 8, t, cur ? C_BLUE : C_WHITE, -1);
        g_char(&scr, x + tw - 8, 8, 0xB3, cur ? C_BLUE : C_LTCYAN, -1);
        tab_x[i] = x;
        tab_w[i] = tw;
        ntabs = i + 1;
        x += tw;
    }
    if (!nwins) put(0, 8, " no tabs", C_LTCYAN, C_CYAN);
    g_char(&scr, btn_kbd_x, 8, 0xDD, C_LTCYAN, C_CYAN);
    put(btn_kbd_x + 8, 8, kb, C_YELLOW, C_BLUE);
    put(btn_learn_x, 8, "[LEARN]", C_WHITE, C_RED);
    put(btn_term_x, 8, "[TERM]", C_WHITE, C_GREEN);
    put(btn_web_x, 8, "[WEB]", C_WHITE, C_PURPLE);
    put(btn_games_x, 8, "[GAMES]", C_BLACK, C_YELLOW);
}

static void build_ticker(void) {
    u64 r = k_rand();
    char words[160] = "";
    for (int i = 0; i < 6; i++) {
        strlcat(words, oracle_words[(r >> (i * 6)) % COUNT(oracle_words)], sizeof words);
        strlcat(words, " ", sizeof words);
    }
    snprintf(ticker_text, sizeof ticker_text,
             "  \x04 %s  \x04 ORACLE: %s \x04 %s  \x04 up %llus \x04 %s ",
             ticker_tips[(r >> 40) % COUNT(ticker_tips)], words,
             ticker_tips[(r >> 48) % COUNT(ticker_tips)], g_ticks / 1000,
             g_fs_live ? "LIVE CD: files stay in memory only" : "files are saved to disk");
    ticker_len = (int)strlen(ticker_text);
}

static void draw_ticker(void) {
    int y = SCR_H - TICK_H;
    g_rect(&scr, 0, y, SCR_W, TICK_H, C_BLACK);
    if (!g_settings.ticker) {
        put(0, y, " ticker off (BIOS setup)", C_DKGRAY, C_BLACK);
        return;
    }
    if (!ticker_len) build_ticker();
    int total = ticker_len * 8 + SCR_W;
    static int last_wrap;
    int wrap = ticker_pos / total;
    if (wrap != last_wrap) {
        last_wrap = wrap;
        build_ticker();
        total = ticker_len * 8 + SCR_W;
    }
    int off = ticker_pos % total;
    for (int i = 0; i < ticker_len; i++) {
        int cx = SCR_W - off + i * 8;
        if (cx >= SCR_W) break;
        if (cx < -8) continue;
        char c = ticker_text[i];
        int col = c == '\x04' ? C_LTRED : (i % 50 < 25 ? C_LTGREEN : C_YELLOW);
        g_char(&scr, cx, y, (u8)c, col, -1);
    }
}

// Alt+Tab: hold Alt, press Tab to walk the windows, let go of Alt to pick
static bool sw_open;
static int sw_sel, sw_n;
static Window *sw_list[MAX_WINS];

static void switcher_step(int dir) {
    if (!sw_open) {
        sw_n = 0;
        for (int k = nz - 1; k >= 0; k--) sw_list[sw_n++] = zord[k];   // most recent first
        if (sw_n < 2) { if (sw_n) win_focus(sw_list[0]); return; }
        sw_open = true;
        sw_sel = 0;
    }
    sw_sel = (sw_sel + dir + sw_n) % sw_n;
    dirty = true;
}

static bool still_open(Window *w) {
    for (int i = 0; i < nwins; i++) if (wins[i] == w) return true;
    return false;
}

static void draw_switcher(Canvas *c) {
    int rows = MIN(sw_n, 14);
    int w = 360, h = rows * 14 + 30;
    int x = (SCR_W - w) / 2, y = (SCR_H - h) / 2;
    shade(c, x + 6, y + 6, w, h);
    g_rect(c, x, y, w, h, C_WHITE);
    g_box(c, x, y, w, h, C_BLUE);
    g_box(c, x + 2, y + 2, w - 4, h - 4, C_BLUE);
    g_text(c, x + 10, y + 8, "SWITCH TO", C_RED, -1);
    g_text(c, x + w - 8 * 18 - 8, y + 8, "Tab next, let go", C_DKGRAY, -1);
    int first = MAX(0, sw_sel - rows + 1);
    for (int i = 0; i < rows; i++) {
        int k = first + i;
        if (k >= sw_n || !still_open(sw_list[k])) continue;
        Window *win = sw_list[k];
        int yy = y + 22 + i * 14;
        bool sel = k == sw_sel;
        if (sel) g_rect(c, x + 6, yy - 2, w - 12, 13, C_BLUE);
        g_char(c, x + 12, yy + 1, sel ? 0x10 : 0xF9, sel ? C_YELLOW : C_DKGRAY, -1);
        char t[48];
        snprintf(t, sizeof t, "%.36s%s", win->title, (win->flags & WF_HIDDEN) ? "  (minimized)" : "");
        g_text(c, x + 26, yy + 1, t, sel ? C_WHITE : C_BLUE, -1);
    }
}

// the calendar under the clock
static bool cal_open;
static int cal_shift;                // months away from this one
#define CAL_X 72
#define CAL_Y 9
#define CAL_W 200
#define CAL_H 112

static int days_in(int y, int m) {
    static const int d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return d[m - 1] + (m == 2 && ((y % 4 == 0 && y % 100) || y % 400 == 0));
}

static int weekday(int y, int m, int d) {          // 0 Sunday
    static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

static void draw_calendar(Canvas *c) {
    static const char *names[12] = { "January", "February", "March", "April", "May", "June", "July",
                                     "August", "September", "October", "November", "December" };
    DateTime now;
    rtc_now(&now);
    int y = now.year, m = now.month + cal_shift;
    while (m < 1) { m += 12; y--; }
    while (m > 12) { m -= 12; y++; }
    shade(c, CAL_X + 6, CAL_Y + 6, CAL_W, CAL_H);
    g_rect(c, CAL_X, CAL_Y, CAL_W, CAL_H, C_WHITE);
    g_box(c, CAL_X, CAL_Y, CAL_W, CAL_H, C_BLUE);
    g_rect(c, CAL_X + 2, CAL_Y + 2, CAL_W - 4, 12, C_BLUE);
    char t[32];
    snprintf(t, sizeof t, "%s %d", names[m - 1], y);
    g_text(c, CAL_X + (CAL_W - (int)strlen(t) * 8) / 2, CAL_Y + 4, t, C_YELLOW, -1);
    g_char(c, CAL_X + 6, CAL_Y + 4, 0x11, C_WHITE, -1);
    g_char(c, CAL_X + CAL_W - 14, CAL_Y + 4, 0x10, C_WHITE, -1);
    static const char *wd[7] = { "Mo", "Tu", "We", "Th", "Fr", "Sa", "Su" };
    for (int i = 0; i < 7; i++) g_text(c, CAL_X + 10 + i * 26, CAL_Y + 18, wd[i], i >= 5 ? C_RED : C_DKGRAY, -1);
    int col = (weekday(y, m, 1) + 6) % 7, row = 0;
    for (int d = 1; d <= days_in(y, m); d++) {
        int x = CAL_X + 8 + col * 26, yy = CAL_Y + 30 + row * 13;
        bool today = d == now.day && m == now.month && y == now.year;
        if (today) g_rect(c, x - 2, yy - 2, 22, 12, C_RED);
        snprintf(t, sizeof t, "%2d", d);
        g_text(c, x + 2, yy, t, today ? C_WHITE : col >= 5 ? C_RED : C_BLUE, -1);
        if (++col == 7) { col = 0; row++; }
    }
}

// PrtSc (or Ctrl+Alt+P): the screen as an 8-bit BMP in /Home/Screenshots
static bool no_cursor;
static void compose(void);

static void screenshot(void) {
    no_cursor = true;
    compose();
    no_cursor = false;
    u32 pal = 256 * 4, off = 14 + 40 + pal, size = off + SCR_W * SCR_H;
    u8 *b = kcalloc_sys(size);
    if (!b) { wm_toast("Not enough memory for a screenshot"); return; }
    b[0] = 'B'; b[1] = 'M';
    memcpy(b + 2, &size, 4);
    memcpy(b + 10, &off, 4);
    u32 hs = 40, bpp = 8, cnt = 256;
    i32 w = SCR_W, h = SCR_H;
    memcpy(b + 14, &hs, 4);
    memcpy(b + 18, &w, 4);
    memcpy(b + 22, &h, 4);
    b[26] = 1;
    memcpy(b + 28, &bpp, 2);
    memcpy(b + 46, &cnt, 4);
    for (int i = 0; i < 256; i++) {
        u32 c = g_palette[i];
        b[54 + i * 4] = c & 255; b[55 + i * 4] = (c >> 8) & 255; b[56 + i * 4] = (c >> 16) & 255;
    }
    for (int y = 0; y < SCR_H; y++) memcpy(b + off + (SCR_H - 1 - y) * SCR_W, frame + y * SCR_W, SCR_W);
    fs_mkdir("/", "/Home/Screenshots");
    char path[64];
    for (int n = 1; n < 10000; n++) {
        snprintf(path, sizeof path, "/Home/Screenshots/shot_%03d.bmp", n);
        if (!fs_lookup("/", path)) break;
    }
    bool ok = fs_write("/", path, b, size) != NULL;
    kfree(b);
    char msg[96];
    snprintf(msg, sizeof msg, ok ? "Screenshot saved: %s" : "Could not save %s", path);
    wm_toast(msg);
    sound_beep(1800, 25);
}

static bool fullscreen_up(void) {
    return active && active->fullscreen && !(active->flags & WF_HIDDEN);
}

static void compose(void) {
    if (fullscreen_up()) {
        Canvas *src = (active->flags & WF_FLIPPED) && active->front.px ? &active->front : &active->canvas;
        g_blit(&scr, 0, 0, src);
        src->dirty = false;
        active->canvas.dirty = false;
        anim_on = false;
        build_darken();
        if (sw_open) draw_switcher(&scr);
        draw_toast(&scr);
        gfx_present(frame);
        return;
    }
    build_darken();
    anim_on = false;
    memcpy(frame, back_px, sizeof frame);
    draw_windows();
    draw_zooms(&scr);
    draw_bars();
    draw_ticker();
    if (cal_open) draw_calendar(&scr);
    if (menu_open) draw_menu();
    if (sw_open) draw_switcher(&scr);
    draw_toast(&scr);
    if (!no_cursor) draw_cursor(g_mouse_x, g_mouse_y);
    gfx_present(frame);
}

static bool needs_redraw(void) {
    if (dirty) return true;
    for (int k = 0; k < nz; k++) {
        Window *w = zord[k];
        if (w->flags & WF_HIDDEN) continue;
        if (w->flags & WF_FLIPPED ? w->front.dirty : w->canvas.dirty) return true;
    }
    return false;
}

// ------------------------------------------------------------------ input

static bool in_client(Window *w, int x, int y) {
    return w && x >= w->x && y >= w->y && x < w->x + w->w && y < w->y + w->h;
}

static void to_client(Window *w, Event *e) {
    e->x -= w->x;
    e->y -= w->y;
}

static void handle_mouse(Event *e) {
    int mx = e->x, my = e->y;
    Window *w = active;
    if (e->type == EV_MMOVE) {
        dirty = true;
        if (drag_mode && drag_win) {
            Window *dw = drag_win;
            if (drag_mode == 1) { dw->x = mx - drag_dx; dw->y = my - drag_dy; dw->maximized = false; clamp_pos(dw); }
            else {
                int cw = CLAMP((mx + drag_dx - dw->x) & ~7, 120, SCR_W - 2 * FRAME);
                int ch = CLAMP((my + drag_dy - dw->y) & ~7, 64, SCR_H - TICK_H - FRAME - dw->y);
                dw->maximized = false;
                realloc_canvas(dw, cw, ch);
            }
            return;
        }
        if (menu_open) {
            menu_hover = menu_item_at(mx, my);
            return;
        }
        Window *t = capture ? capture : w;
        if (t && (capture || in_client(t, mx, my))) {
            Event c = *e;
            to_client(t, &c);
            win_push(t, &c);
        }
        return;
    }
    if (e->type == EV_WHEEL) {
        if (w) {
            Event c = *e;
            to_client(w, &c);
            win_push(w, &c);
        }
        return;
    }
    if (e->type == EV_MUP) {
        if (drag_mode) { drag_mode = 0; drag_win = NULL; return; }
        if (capture) {
            Event c = *e;
            to_client(capture, &c);
            win_push(capture, &c);
            if (!g_mouse_btn) capture = NULL;
        }
        return;
    }
    // EV_MDOWN
    if (cal_open) {
        if (mx >= CAL_X && mx < CAL_X + CAL_W && my >= CAL_Y && my < CAL_Y + CAL_H) {
            if (my < CAL_Y + 16 && mx < CAL_X + 24) cal_shift--;
            else if (my < CAL_Y + 16 && mx >= CAL_X + CAL_W - 24) cal_shift++;
            dirty = true;
            return;
        }
        cal_open = false;
        dirty = true;
        if (my < 8 && mx >= CAL_X && mx < CAL_X + 28 * 8) return;
    }
    if (menu_open) {
        int i = menu_item_at(mx, my);
        if (i >= 0) menu_activate(i);
        else menu_open = false;
        dirty = true;
        return;
    }
    if (fullscreen_up()) {                       // a full-screen program gets every click
        Event c = *e;
        to_client(active, &c);
        win_push(active, &c);
        capture = active;
        return;
    }
    if (my < 8) {
        if (mx >= CAL_X && mx < CAL_X + 28 * 8) { cal_open = true; cal_shift = 0; dirty = true; return; }
        if (mx < 9 * 8) {
            menu_build();
            menu_open = true;
            menu_hover = -1;
        }
        dirty = true;
        return;
    }
    if (my < BAR_H) {
        if (mx >= btn_games_x) games_open(0);
        else if (mx >= btn_web_x) browser_open(NULL);
        else if (mx >= btn_term_x) shell_open("/Home");
        else if (mx >= btn_learn_x) kiln_open(0);
        else if (mx >= btn_kbd_x) {
            menu_build_kbd(btn_kbd_x);
            menu_open = true;
            menu_hover = -1;
        }
        else
            for (int i = 0; i < ntabs; i++)
                if (mx >= tab_x[i] && mx < tab_x[i] + tab_w[i]) {
                    if (e->key == 1) win_focus(wins[i]);
                    else request_close(wins[i]);
                    break;
                }
        dirty = true;
        return;
    }
    // the topmost visible window under the pointer gets the click
    w = NULL;
    for (int k = nz - 1; k >= 0; k--) {
        Window *c = zord[k];
        if (c->flags & WF_HIDDEN) continue;
        if (mx >= c->x - FRAME && mx < c->x + c->w + FRAME && my >= c->y - FRAME && my < c->y + c->h + FRAME) { w = c; break; }
    }
    if (!w) return;
    if (w != active) win_focus(w);
    int ox = w->x - FRAME, oy = w->y - FRAME, ow = w->w + 2 * FRAME, oh = w->h + 2 * FRAME;
    if (my < oy + 8) {                                   // title bar
        if (mx >= ox + ow - 16) { request_close(w); return; }
        if (mx >= ox + ow - 32 && mx < ox + ow - 24) { toggle_max(w); return; }
        if (mx >= ox + ow - 48 && mx < ox + ow - 40) { minimize(w); return; }
        if (last_title_win == w && g_ticks - last_title_tick < 400) { last_title_win = NULL; toggle_max(w); return; }
        last_title_win = w;
        last_title_tick = g_ticks;
        drag_mode = 1; drag_win = w; drag_dx = mx - w->x; drag_dy = my - w->y;
        return;
    }
    if ((w->flags & WF_RESIZABLE) && mx >= ox + ow - 12 && my >= oy + oh - 12) {   // corner grip
        drag_mode = 2; drag_win = w; drag_dx = w->x + w->w - mx; drag_dy = w->y + w->h - my;
        return;
    }
    if (in_client(w, mx, my)) {
        Event c = *e;
        to_client(w, &c);
        win_push(w, &c);
        capture = w;
    }
}

static void handle_key(Event *e) {
    if (e->type == EV_KEY) {
        bool alt = e->mods & MOD_ALT, ctrl = e->mods & MOD_CTRL, shift = e->mods & MOD_SHIFT;
        if (alt && e->key >= '1' && e->key <= '9') {
            int i = e->key - '1';
            if (i < nwins) win_focus(wins[i]);
            return;
        }
        if (e->key == KEY_TAB && alt) { switcher_step(shift ? -1 : 1); return; }
        if (e->key == KEY_TAB && ctrl) { next_tab(shift ? -1 : 1); return; }
        if (sw_open && e->key == KEY_ESC) { sw_open = false; dirty = true; return; }
        if (e->key == KEY_PRTSC || (e->key == 'p' && ctrl && alt)) { screenshot(); return; }
        if (cal_open && e->key == KEY_ESC) { cal_open = false; dirty = true; return; }
        if (ctrl && (e->key == KEY_PGUP || e->key == KEY_PGDN)) { next_tab(e->key == KEY_PGDN ? 1 : -1); return; }
        if (ctrl && (e->key == 'w' || e->key == 'W')) { request_close(active); return; }
        if (e->key == KEY_F1 && ctrl) { menu_build(); menu_open = !menu_open; dirty = true; return; }
        if (e->key == 'g' && ctrl && alt) { games_open(0); return; }
        if (e->key == 't' && ctrl && alt) { shell_open("/Home"); return; }
        if (e->key == 'b' && ctrl && alt) { browser_open(NULL); return; }
        if (e->key == 'm' && ctrl && alt) { toggle_max(active); return; }
        if (e->key == 'n' && ctrl && alt) { minimize(active); return; }
        if (menu_open && e->key == KEY_ESC) { menu_open = false; dirty = true; return; }
    }
    Window *f = active;
    if (!f) return;
    if (e->type == EV_KEY && (e->key == 'c' || e->key == 'C') && (e->mods & MOD_CTRL) && f->owner)
        f->owner->brk = true;
    win_push(f, e);
}

void wm_init(void) {
    build_backdrop();
}

static void update_cpu(void) {
    if (g_ticks - cpu_last_tick < 500) return;
    u64 now = rdtsc(), idle = g_idle_tsc;
    if (cpu_last_tsc) {
        u64 dt = now - cpu_last_tsc, di = idle - cpu_last_idle;
        int p = dt ? 100 - (int)(di * 100 / dt) : 0;
        p = CLAMP(p, 0, 100);
        if (p != cpu_pct) dirty = true;
        cpu_pct = p;
    }
    cpu_last_tsc = now;
    cpu_last_idle = idle;
    cpu_last_tick = g_ticks;
}

void wm_main(void) {
    u64 next = g_ticks;
    int last_back = -1;
    for (;;) {
        Event e;
        while (input_poll(&e)) {
            if (e.type == EV_KEY || e.type == EV_KEYUP) handle_key(&e);
            else handle_mouse(&e);
        }
        fs_maybe_sync();
        net_poll();
        update_cpu();
        if (g_kbd_switch) { g_kbd_switch = 0; kbd_toggle(); dirty = true; }
        if (sw_open && !g_keydown[KEY_ALT]) {          // Alt let go: go to the picked window
            sw_open = false;
            if (sw_sel < sw_n && still_open(sw_list[sw_sel])) win_focus(sw_list[sw_sel]);
            dirty = true;
        }
        static bool toast_was;
        bool toast_now = g_ticks < toast_until;
        if (anim_on || toast_now != toast_was) dirty = true;
        toast_was = toast_now;
        if (g_settings.desk_color != last_back) {
            last_back = g_settings.desk_color;
            build_backdrop();
            dirty = true;
        }
        static u64 last_check;
        if (g_ticks - last_check > 200) {
            last_check = g_ticks;
            DateTime dt;
            rtc_now(&dt);
            if (dt.sec != last_sec) dirty = true;
        }
        int tp = (int)(g_ticks / 28);
        if (g_settings.ticker && tp != ticker_pos) {
            ticker_pos = tp;
            dirty = true;
        }
        static u64 last_act;
        if (!fullscreen_up() && g_ticks - last_act >= 200) { last_act = g_ticks; act_stale = true; dirty = true; }   // live activity background
        for (int k = 0; k < nz; k++)
            if (!(zord[k]->flags & WF_HIDDEN) && zord[k]->term && zord[k]->term->dirty) term_render(zord[k]->term);
        if (needs_redraw()) {
            dirty = false;
            compose();
        }
        next += 16;
        if (next < g_ticks) next = g_ticks;
        task_sleep(next > g_ticks ? next - g_ticks : 0);
    }
}
