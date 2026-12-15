// gfx.c - the 256-color palette, drawing on 8-bit canvases, fonts, and
// pushing the composed 640x480 frame to the real framebuffer (scaled up).
#include "kernel.h"

u32 g_palette[256];
u8 g_font8[256 * 8];
u8 g_font16[256 * 16];

static u32 *fb;
static u32 fb_pitch, fb_w, fb_h;
static int scale, off_x, off_y;
static u32 *line_buf;

static const u32 base16[16] = {
    0x0E0F16, // black
    0x2A44A8, // blue
    0x2F8A3F, // green
    0x1F8C8C, // cyan
    0xB3302E, // red
    0x7C3B9F, // purple
    0xC4722A, // orange
    0xB5B6BE, // light gray
    0x50525E, // dark gray
    0x5E8EF2, // light blue
    0x6CD46E, // light green
    0x5CD9D9, // light cyan
    0xF0625C, // light red
    0xE27DD2, // pink
    0xF3D64C, // yellow
    0xF4F4EE, // white
};

void gfx_set_palette(int i, int r, int g, int b) {
    if (i < 0 || i > 255) return;
    g_palette[i] = ((u32)(r & 255) << 16) | ((u32)(g & 255) << 8) | (u32)(b & 255);
    wm_dirty();
}

int gfx_rgb(int r, int g, int b) {
    int best = 0;
    u32 bd = ~0u;
    for (int i = 0; i < 256; i++) {
        int pr = (g_palette[i] >> 16) & 255, pg = (g_palette[i] >> 8) & 255, pb = g_palette[i] & 255;
        u32 d = (u32)((pr - r) * (pr - r) * 3 + (pg - g) * (pg - g) * 4 + (pb - b) * (pb - b) * 2);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

// the standard palette: 16 named colors, a 6x6x6 color cube, 24 grays
int g_palette_task;                 // the task that changed the palette, 0 if none

void gfx_default_palette(void) {
    for (int i = 0; i < 16; i++) g_palette[i] = base16[i];
    static const int lv[6] = { 0, 51, 102, 153, 204, 255 };
    for (int r = 0; r < 6; r++)
        for (int g = 0; g < 6; g++)
            for (int b = 0; b < 6; b++)
                g_palette[16 + r * 36 + g * 6 + b] = (lv[r] << 16) | (lv[g] << 8) | lv[b];
    for (int i = 0; i < 24; i++) {
        int v = 8 + i * 10;
        g_palette[232 + i] = (v << 16) | (v << 8) | v;
    }
    g_palette_task = 0;
    wm_dirty();
}

void gfx_init(BootInfo *bi) {
    gfx_default_palette();
    if (bi->font8) memcpy(g_font8, (void *)bi->font8, sizeof g_font8);
    if (bi->font16) memcpy(g_font16, (void *)bi->font16, sizeof g_font16);
    fb = (u32 *)bi->fb_addr;
    fb_pitch = bi->pitch;
    fb_w = bi->width;
    fb_h = bi->height;
    scale = MIN(fb_w / SCR_W, fb_h / SCR_H);
    if (scale < 1) scale = 1;
    off_x = (fb_w - SCR_W * scale) / 2;
    off_y = (fb_h - SCR_H * scale) / 2;
    line_buf = kmalloc_sys(SCR_W * scale * 4);
    for (u32 y = 0; y < fb_h; y++) memset((u8 *)fb + y * fb_pitch, 0, fb_w * 4);
    klog("video: %ux%u, drawing 640x480 at %dx", fb_w, fb_h, scale);
}

// Only rows that changed since the last frame are converted and written: video
// memory writes are the slow part (in VirtualBox the host also redraws what was
// written), and most frames change a few rows, like the clock or a cursor.
static u8 *prev_frame;
static u32 prev_pal_sum;

static bool row_same(const u8 *a, const u8 *b) {
    const u64 *x = (const u64 *)a, *y = (const u64 *)b;
    for (int i = 0; i < SCR_W / 8; i++) if (x[i] != y[i]) return false;
    return true;
}

void gfx_present(const u8 *frame) {
    if (!fb) return;
    u32 pal_sum = 0;
    for (int i = 0; i < 256; i++) pal_sum = pal_sum * 31 + g_palette[i];
    bool full = !prev_frame || pal_sum != prev_pal_sum;
    if (!prev_frame) prev_frame = kmalloc_sys(SCR_W * SCR_H);
    prev_pal_sum = pal_sum;
    for (int y = 0; y < SCR_H; y++) {
        const u8 *src = frame + y * SCR_W;
        if (!full && row_same(src, prev_frame + y * SCR_W)) continue;
        if (prev_frame) memcpy(prev_frame + y * SCR_W, src, SCR_W);
        u32 *dst = (u32 *)((u8 *)fb + (u64)(off_y + y * scale) * fb_pitch) + off_x;
        if (scale == 1) {
            for (int x = 0; x < SCR_W; x++) dst[x] = g_palette[src[x]];
            continue;
        }
        if (scale == 2) {
            u64 *l = (u64 *)line_buf;
            for (int x = 0; x < SCR_W; x++) {
                u64 c = g_palette[src[x]];
                l[x] = c | (c << 32);
            }
        } else {
            u32 *l = line_buf;
            for (int x = 0; x < SCR_W; x++) {
                u32 c = g_palette[src[x]];
                for (int k = 0; k < scale; k++) *l++ = c;
            }
        }
        for (int k = 0; k < scale; k++)
            memcpy((u8 *)dst + (u64)k * fb_pitch, line_buf, SCR_W * scale * 4);
    }
}

// ------------------------------------------------------------------ canvas

bool canvas_init(Canvas *c, int w, int h, bool sys) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    c->px = sys ? kcalloc_sys((usize)w * h) : kcalloc((usize)w * h);
    if (!c->px) return false;
    c->w = w;
    c->h = h;
    canvas_unclip(c);
    c->dirty = true;
    return true;
}

void canvas_free(Canvas *c) {
    kfree(c->px);
    c->px = NULL;
    c->w = c->h = 0;
}

void canvas_unclip(Canvas *c) {
    c->cx0 = 0;
    c->cy0 = 0;
    c->cx1 = c->w;
    c->cy1 = c->h;
}

void canvas_clip(Canvas *c, int x, int y, int w, int h) {
    c->cx0 = MAX(0, x);
    c->cy0 = MAX(0, y);
    c->cx1 = MIN(c->w, x + w);
    c->cy1 = MIN(c->h, y + h);
}

#define INCLIP(c, x, y) ((x) >= (c)->cx0 && (x) < (c)->cx1 && (y) >= (c)->cy0 && (y) < (c)->cy1)

void g_clear(Canvas *c, int color) {
    if (!c->px) return;
    memset(c->px, color, (usize)c->w * c->h);
    c->dirty = true;
}

void g_pixel(Canvas *c, int x, int y, int color) {
    if (INCLIP(c, x, y)) {
        c->px[y * c->w + x] = color;
        c->dirty = true;
    }
}

int g_get(Canvas *c, int x, int y) {
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return -1;
    return c->px[y * c->w + x];
}

void g_hline(Canvas *c, int x0, int x1, int y, int color) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y < c->cy0 || y >= c->cy1) return;
    x0 = MAX(x0, c->cx0);
    x1 = MIN(x1, c->cx1 - 1);
    if (x0 > x1) return;
    memset(c->px + y * c->w + x0, color, x1 - x0 + 1);
    c->dirty = true;
}

void g_vline(Canvas *c, int x, int y0, int y1, int color) {
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (x < c->cx0 || x >= c->cx1) return;
    y0 = MAX(y0, c->cy0);
    y1 = MIN(y1, c->cy1 - 1);
    for (int y = y0; y <= y1; y++) c->px[y * c->w + x] = color;
    c->dirty = true;
}

void g_line(Canvas *c, int x0, int y0, int x1, int y1, int color) {
    if (y0 == y1) { g_hline(c, x0, x1, y0, color); return; }
    if (x0 == x1) { g_vline(c, x0, y0, y1, color); return; }
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (int guard = 0; guard < 100000; guard++) {
        if (INCLIP(c, x0, y0)) c->px[y0 * c->w + x0] = color;
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
    c->dirty = true;
}

void g_rect(Canvas *c, int x, int y, int w, int h, int color) {
    if (w <= 0 || h <= 0) return;
    int y1 = MIN(y + h, c->cy1);
    for (int yy = MAX(y, c->cy0); yy < y1; yy++) g_hline(c, x, x + w - 1, yy, color);
}

void g_box(Canvas *c, int x, int y, int w, int h, int color) {
    if (w <= 0 || h <= 0) return;
    g_hline(c, x, x + w - 1, y, color);
    g_hline(c, x, x + w - 1, y + h - 1, color);
    g_vline(c, x, y, y + h - 1, color);
    g_vline(c, x + w - 1, y, y + h - 1, color);
}

void g_circle(Canvas *c, int cx, int cy, int r, int color) {
    if (r < 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        g_pixel(c, cx + x, cy + y, color); g_pixel(c, cx - x, cy + y, color);
        g_pixel(c, cx + x, cy - y, color); g_pixel(c, cx - x, cy - y, color);
        g_pixel(c, cx + y, cy + x, color); g_pixel(c, cx - y, cy + x, color);
        g_pixel(c, cx + y, cy - x, color); g_pixel(c, cx - y, cy - x, color);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

void g_disc(Canvas *c, int cx, int cy, int r, int color) {
    if (r < 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        g_hline(c, cx - x, cx + x, cy + y, color);
        g_hline(c, cx - x, cx + x, cy - y, color);
        g_hline(c, cx - y, cx + y, cy + x, color);
        g_hline(c, cx - y, cx + y, cy - x, color);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

void g_tri(Canvas *c, int x0, int y0, int x1, int y1, int x2, int y2, int color) {
    // sort by y
    if (y1 < y0) { int t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
    if (y2 < y0) { int t = x0; x0 = x2; x2 = t; t = y0; y0 = y2; y2 = t; }
    if (y2 < y1) { int t = x1; x1 = x2; x2 = t; t = y1; y1 = y2; y2 = t; }
    if (y2 == y0) {
        g_hline(c, MIN(x0, MIN(x1, x2)), MAX(x0, MAX(x1, x2)), y0, color);
        return;
    }
    int ys = MAX(y0, c->cy0), ye = MIN(y2, c->cy1 - 1);
    for (int y = ys; y <= ye; y++) {
        // long edge 0-2
        i64 xa = x0 + (i64)(x2 - x0) * (y - y0) / (y2 - y0);
        i64 xb;
        if (y < y1) xb = (y1 == y0) ? x1 : x0 + (i64)(x1 - x0) * (y - y0) / (y1 - y0);
        else xb = (y2 == y1) ? x1 : x1 + (i64)(x2 - x1) * (y - y1) / (y2 - y1);
        g_hline(c, (int)xa, (int)xb, y, color);
    }
}

void g_char(Canvas *c, int x, int y, u8 ch, int fg, int bg) {
    const u8 *glyph = g_font8 + ch * 8;
    if (x >= c->cx0 && y >= c->cy0 && x + 8 <= c->cx1 && y + 8 <= c->cy1) {
        for (int r = 0; r < 8; r++) {
            u8 bits = glyph[r];
            u8 *row = c->px + (y + r) * c->w + x;
            for (int b = 0; b < 8; b++) {
                if (bits & (0x80 >> b)) row[b] = fg;
                else if (bg >= 0) row[b] = bg;
            }
        }
    } else {
        for (int r = 0; r < 8; r++)
            for (int b = 0; b < 8; b++) {
                if (glyph[r] & (0x80 >> b)) g_pixel(c, x + b, y + r, fg);
                else if (bg >= 0) g_pixel(c, x + b, y + r, bg);
            }
    }
    c->dirty = true;
}

int g_textn(Canvas *c, int x, int y, const char *s, int n, int fg, int bg) {
    for (int i = 0; i < n && s[i]; i++) {
        g_char(c, x, y, (u8)s[i], fg, bg);
        x += 8;
    }
    return x;
}

int g_text(Canvas *c, int x, int y, const char *s, int fg, int bg) {
    return g_textn(c, x, y, s, 0x7FFFFFFF, fg, bg);
}

void g_char_big(Canvas *c, int x, int y, u8 ch, int fg, int sc) {
    const u8 *glyph = g_font8 + ch * 8;
    for (int r = 0; r < 8; r++)
        for (int b = 0; b < 8; b++)
            if (glyph[r] & (0x80 >> b)) g_rect(c, x + b * sc, y + r * sc, sc, sc, fg);
}

int g_text_big(Canvas *c, int x, int y, const char *s, int fg, int sc) {
    if (sc < 1) sc = 1;
    for (; *s; s++) {
        g_char_big(c, x, y, (u8)*s, fg, sc);
        x += 8 * sc;
    }
    return x;
}

void g_char16(Canvas *c, int x, int y, u8 ch, int fg, int bg) {
    const u8 *glyph = g_font16 + ch * 16;
    for (int r = 0; r < 16; r++)
        for (int b = 0; b < 8; b++) {
            if (glyph[r] & (0x80 >> b)) g_pixel(c, x + b, y + r, fg);
            else if (bg >= 0) g_pixel(c, x + b, y + r, bg);
        }
}

int g_text16(Canvas *c, int x, int y, const char *s, int fg, int bg) {
    for (; *s; s++) {
        g_char16(c, x, y, (u8)*s, fg, bg);
        x += 8;
    }
    return x;
}

void g_sprite(Canvas *c, int x, int y, const u8 *data, int w, int h, int sc) {
    if (sc < 1) sc = 1;
    for (int r = 0; r < h; r++)
        for (int k = 0; k < w; k++) {
            u8 v = data[r * w + k];
            if (!v) continue;
            if (sc == 1) g_pixel(c, x + k, y + r, v);
            else g_rect(c, x + k * sc, y + r * sc, sc, sc, v);
        }
}

void g_blit(Canvas *dst, int x, int y, const Canvas *src) {
    int x0 = MAX(x, dst->cx0), x1 = MIN(x + src->w, dst->cx1);
    int y0 = MAX(y, dst->cy0), y1 = MIN(y + src->h, dst->cy1);
    if (x0 >= x1) return;
    for (int yy = y0; yy < y1; yy++)
        memcpy(dst->px + yy * dst->w + x0, src->px + (yy - y) * src->w + (x0 - x), x1 - x0);
    dst->dirty = true;
}

// The Ziggurat mark: a stepped pyramid, 16 x 12 units.
void g_logo(Canvas *c, int x, int y, int sc) {
    static const char *art[12] = {
        "      .YY.      ",
        "      YOOY      ",
        "    YYYYYYYY    ",
        "    OOODDOOO    ",
        "    OOODDOOO    ",
        "  YYYYYDDYYYYY  ",
        "  OOOOODDOOOOO  ",
        "  OOOOODDOOOOO  ",
        "YYYYYYYDDYYYYYYY",
        "OOOOOOODDOOOOOOO",
        "OOOOOOODDOOOOOOO",
        "RRRRRRRRRRRRRRRR",
    };
    for (int r = 0; r < 12; r++)
        for (int k = 0; k < 16; k++) {
            int col;
            switch (art[r][k]) {
            case 'Y': col = C_YELLOW; break;
            case 'O': col = C_ORANGE; break;
            case 'D': col = 130; break;           // dark brown stairs
            case 'R': col = C_RED; break;
            case '.': col = C_ORANGE; break;
            default: continue;
            }
            g_rect(c, x + k * sc, y + r * sc, sc, sc, col);
        }
}
