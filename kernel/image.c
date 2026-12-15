// image.c - pictures: decoding, finding, and turning them into screen pixels.
//
// Formats are recognized by their contents, not their names:
//   JPEG (baseline and progressive), PNG, BMP, GIF (with animation), TGA, PSD,
//   HDR, PIC and binary PNM come from stb_image (public domain, stb_image.h);
//   QOI, ICO / CUR, PCX and text PNM (P1-P3) are decoded here.
// build.py turns formats that need heavy decoders (WebP, TIFF, AVIF, HEIC, ...)
// into PNG data when it copies them in, keeping their names.
//
// Screens here have 256 colors, so pictures are resized by averaging and then
// Floyd-Steinberg dithered onto the palette.
#include "kernel.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
#pragma GCC diagnostic ignored "-Wtype-limits"
#pragma GCC diagnostic ignored "-Wshift-negative-value"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#define STBI_NO_STDIO
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_ASSERT(x) ((void)0)
#define STBI_MALLOC(n) kmalloc(n)
#define STBI_REALLOC(p, n) krealloc(p, n)
#define STBI_FREE(p) kfree(p)
#define STBI_MAX_DIMENSIONS 16384
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#pragma GCC diagnostic pop

static const char *exts[] = {
    "png", "jpg", "jpeg", "jpe", "jfif", "pjpeg", "pjp", "bmp", "dib", "gif", "tga", "icb", "vda", "vst",
    "psd", "hdr", "pic", "ppm", "pgm", "pbm", "pnm", "pam", "qoi", "ico", "cur", "pcx",
    "webp", "tif", "tiff", "avif", "heic", "heif", "jxl", "jp2", "j2k", "dds", "apng", "img", NULL,
};

bool img_is_image_name(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot) return false;
    for (int i = 0; exts[i]; i++)
        if (!strcasecmp(dot + 1, exts[i])) return true;
    return false;
}

// a picture by name: the path as given, then the same name in /Images
bool img_find(const char *cwd, const char *name, char *out, usize cap) {
    FsNode *f = fs_lookup(cwd, name);
    if (!f || f->dir) {
        char p[256];
        snprintf(p, sizeof p, "/Images/%s", name);
        f = fs_lookup("/", p);
        if (!f || f->dir) {
            // allow leaving the extension out: "PrintImg(dog_grin)"
            FsNode *d = fs_lookup("/", "/Images");
            int nl = (int)strlen(name);
            f = NULL;
            for (FsNode *c = d && d->dir ? d->child : NULL; c; c = c->next)
                if (!c->dir && !strncasecmp(c->name, name, nl) && c->name[nl] == '.' && img_is_image_name(c->name)) { f = c; break; }
            if (!f) return false;
        }
    }
    fs_path_of(f, out, cap);
    return true;
}

// ------------------------------------------------------------------ small decoders of our own

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u16 le16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

static u8 *qoi_decode(const u8 *d, u32 len, int *w, int *h) {
    if (len < 22) return NULL;
    u32 W = be32(d + 4), H = be32(d + 8);
    if (!W || !H || W > 16384 || H > 16384) return NULL;
    u8 *out = kmalloc((usize)W * H * 4);
    if (!out) return NULL;
    u8 idx[64][4];
    memset(idx, 0, sizeof idx);
    u8 px[4] = { 0, 0, 0, 255 };
    u32 p = 14, run = 0, n = W * H;
    for (u32 i = 0; i < n; i++) {
        if (run) run--;
        else if (p < len) {
            u8 b = d[p++];
            if (b == 0xFE && p + 3 <= len) { px[0] = d[p]; px[1] = d[p + 1]; px[2] = d[p + 2]; p += 3; }
            else if (b == 0xFF && p + 4 <= len) { memcpy(px, d + p, 4); p += 4; }
            else if ((b & 0xC0) == 0x00) memcpy(px, idx[b], 4);
            else if ((b & 0xC0) == 0x40) {
                px[0] += ((b >> 4) & 3) - 2; px[1] += ((b >> 2) & 3) - 2; px[2] += (b & 3) - 2;
            } else if ((b & 0xC0) == 0x80 && p < len) {
                u8 b2 = d[p++];
                int dg = (b & 63) - 32;
                px[0] += dg - 8 + ((b2 >> 4) & 15); px[1] += dg; px[2] += dg - 8 + (b2 & 15);
            } else if ((b & 0xC0) == 0xC0) run = b & 63;
            memcpy(idx[(px[0] * 3 + px[1] * 5 + px[2] * 7 + px[3] * 11) % 64], px, 4);
        }
        memcpy(out + (usize)i * 4, px, 4);
    }
    *w = (int)W;
    *h = (int)H;
    return out;
}

static u8 *pcx_decode(const u8 *d, u32 len, int *w, int *h) {
    if (len < 128 || d[0] != 10 || d[2] != 1) return NULL;
    int bpp = d[3], planes = d[65], bpl = le16(d + 66);
    int W = le16(d + 8) - le16(d + 4) + 1, H = le16(d + 10) - le16(d + 6) + 1;
    if (W <= 0 || H <= 0 || W > 16384 || H > 16384 || bpp != 8 || (planes != 1 && planes != 3)) return NULL;
    u8 *out = kmalloc((usize)W * H * 4);
    u8 *line = kmalloc((usize)bpl * planes + 2);
    if (!out || !line) { kfree(out); kfree(line); return NULL; }
    const u8 *pal = planes == 1 && len >= 769 && d[len - 769] == 12 ? d + len - 768 : NULL;
    u32 p = 128;
    for (int y = 0; y < H; y++) {
        int k = 0, tot = bpl * planes;
        while (k < tot && p < len) {
            u8 b = d[p++];
            int cnt = 1;
            if ((b & 0xC0) == 0xC0 && p < len) { cnt = b & 0x3F; b = d[p++]; }
            while (cnt-- > 0 && k < tot) line[k++] = b;
        }
        for (int x = 0; x < W; x++) {
            u8 *o = out + ((usize)y * W + x) * 4;
            if (planes == 3) { o[0] = line[x]; o[1] = line[bpl + x]; o[2] = line[2 * bpl + x]; }
            else if (pal) { o[0] = pal[line[x] * 3]; o[1] = pal[line[x] * 3 + 1]; o[2] = pal[line[x] * 3 + 2]; }
            else o[0] = o[1] = o[2] = line[x];
            o[3] = 255;
        }
    }
    kfree(line);
    *w = W;
    *h = H;
    return out;
}

// P1 / P2 / P3: the text kinds of PBM / PGM / PPM
static int pnm_num(const u8 *d, u32 len, u32 *p) {
    for (;;) {
        while (*p < len && isspace(d[*p])) (*p)++;
        if (*p < len && d[*p] == '#') { while (*p < len && d[*p] != '\n') (*p)++; continue; }
        break;
    }
    int v = 0, any = 0;
    while (*p < len && isdigit(d[*p])) { v = v * 10 + d[*p] - '0'; (*p)++; any = 1; }
    return any ? v : -1;
}

static u8 *pnm_text_decode(const u8 *d, u32 len, int *w, int *h) {
    int kind = d[1] - '0';
    u32 p = 2;
    int W = pnm_num(d, len, &p), H = pnm_num(d, len, &p);
    int maxv = kind == 1 ? 1 : pnm_num(d, len, &p);
    if (W <= 0 || H <= 0 || W > 16384 || H > 16384 || maxv <= 0) return NULL;
    u8 *out = kmalloc((usize)W * H * 4);
    if (!out) return NULL;
    for (int i = 0; i < W * H; i++) {
        u8 *o = out + (usize)i * 4;
        if (kind == 1) {
            while (p < len && !(d[p] == '0' || d[p] == '1')) p++;
            int v = p < len ? d[p++] - '0' : 0;
            o[0] = o[1] = o[2] = v ? 0 : 255;
        } else if (kind == 2) {
            int v = pnm_num(d, len, &p);
            o[0] = o[1] = o[2] = (u8)(CLAMP(v, 0, maxv) * 255 / maxv);
        } else {
            for (int c = 0; c < 3; c++) {
                int v = pnm_num(d, len, &p);           // once: CLAMP would read the next numbers too
                o[c] = (u8)(CLAMP(v, 0, maxv) * 255 / maxv);
            }
        }
        o[3] = 255;
    }
    *w = W;
    *h = H;
    return out;
}

// ------------------------------------------------------------------ decoding

static const char *type_of(const u8 *d, u32 len) {
    if (len >= 8 && !memcmp(d, "\x89PNG", 4)) return "PNG";
    if (len >= 3 && d[0] == 0xFF && d[1] == 0xD8) return "JPEG";
    if (len >= 6 && !memcmp(d, "GIF8", 4)) return "GIF";
    if (len >= 2 && d[0] == 'B' && d[1] == 'M') return "BMP";
    if (len >= 4 && !memcmp(d, "8BPS", 4)) return "PSD";
    if (len >= 4 && !memcmp(d, "qoif", 4)) return "QOI";
    // ICO / CUR: reserved 0, type 1 or 2, at least one entry whose data lies inside the file
    // (an uncompressed TGA also starts 00 00 02 00, but has no entries there)
    if (len >= 22 && d[0] == 0 && d[1] == 0 && (d[2] == 1 || d[2] == 2) && d[3] == 0 && le16(d + 4) > 0 &&
        le16(d + 4) < 256 && d[9] == 0 && le32(d + 18) >= 6u + 16u * le16(d + 4) && le32(d + 18) < len)
        return d[2] == 1 ? "ICO" : "CUR";
    if (len >= 2 && d[0] == '#' && d[1] == '?') return "HDR";
    if (len >= 4 && le32(d) == 0x5380F634) return "PIC";
    if (len >= 2 && d[0] == 'P' && d[1] >= '1' && d[1] <= '7') return "PNM";
    if (len >= 4 && d[0] == 10 && d[2] == 1) return "PCX";
    if (len >= 12 && !memcmp(d, "RIFF", 4) && !memcmp(d + 8, "WEBP", 4)) return "WebP";
    if (len >= 4 && (!memcmp(d, "II*\0", 4) || !memcmp(d, "MM\0*", 4))) return "TIFF";
    if (len >= 12 && !memcmp(d + 4, "ftyp", 4)) return "AVIF/HEIC";
    return "TGA";                 // TGA has no signature: stb_image tries it last
}

// an ICO / CUR entry is a PNG, or a BMP without its file header and with a doubled height
static u8 *ico_decode(const u8 *d, u32 len, int *w, int *h) {
    int n = le16(d + 4), best = -1;
    u32 bestpix = 0;
    for (int i = 0; i < n && 6 + i * 16 + 16 <= (int)len; i++) {
        const u8 *e = d + 6 + i * 16;
        u32 ew = e[0] ? e[0] : 256, eh = e[1] ? e[1] : 256;
        if (ew * eh > bestpix) { bestpix = ew * eh; best = i; }
    }
    if (best < 0) return NULL;
    const u8 *e = d + 6 + best * 16;
    u32 sz = le32(e + 8), off = le32(e + 12);
    if (off >= len || sz > len - off) return NULL;
    const u8 *img = d + off;
    int comp;
    if (sz >= 8 && !memcmp(img, "\x89PNG", 4)) return stbi_load_from_memory(img, (int)sz, w, h, &comp, 4);
    if (sz < 40) return NULL;
    // give the DIB a file header and its real height
    u8 *bmp = kmalloc(sz + 14);
    memcpy(bmp + 14, img, sz);
    u32 hdr = le32(img), bits = le16(img + 14), clr = le32(img + 32);
    i32 ih = (i32)le32(img + 8) / 2;
    memcpy(bmp + 14 + 8, &ih, 4);
    u32 palsz = bits <= 8 ? (clr ? clr : 1u << bits) * 4 : 0;
    bmp[0] = 'B'; bmp[1] = 'M';
    u32 fsz = sz + 14, dataoff = 14 + hdr + palsz;
    memcpy(bmp + 2, &fsz, 4);
    memset(bmp + 6, 0, 4);
    memcpy(bmp + 10, &dataoff, 4);
    u8 *out = stbi_load_from_memory(bmp, (int)(sz + 14), w, h, &comp, 4);
    kfree(bmp);
    return out;
}

bool img_decode(const u8 *d, u32 len, Image *im, char *err, int errcap) {
    memset(im, 0, sizeof *im);
    if (!d || len < 4) { snprintf(err, errcap, "the file is empty or too short"); return false; }
    const char *t = type_of(d, len);
    strlcpy(im->type, t, sizeof im->type);
    int w = 0, h = 0, comp = 0;
    u8 *px = NULL;
    im->frames = 1;
    if (!strcmp(t, "QOI")) px = qoi_decode(d, len, &w, &h);
    else if (!strcmp(t, "ICO") || !strcmp(t, "CUR")) px = ico_decode(d, len, &w, &h);
    else if (!strcmp(t, "PCX")) px = pcx_decode(d, len, &w, &h);
    else if (!strcmp(t, "PNM") && d[1] >= '1' && d[1] <= '3') px = pnm_text_decode(d, len, &w, &h);
    else if (!strcmp(t, "WebP") || !strcmp(t, "TIFF") || !strcmp(t, "AVIF/HEIC")) {
        snprintf(err, errcap, "%s pictures are converted when the system is built; put this one in system/Images", t);
        return false;
    } else if (!strcmp(t, "GIF")) {
        int *delays = NULL, frames = 0;
        px = stbi_load_gif_from_memory(d, (int)len, &delays, &w, &h, &frames, &comp, 4);
        if (px) { im->frames = MAX(frames, 1); im->delays = delays; }
    } else px = stbi_load_from_memory(d, (int)len, &w, &h, &comp, 4);
    if (!px) {
        const char *why = stbi_failure_reason();
        snprintf(err, errcap, "cannot read this %s picture%s%s", t, why ? ": " : "", why ? why : "");
        return false;
    }
    im->rgba = px;
    im->w = w;
    im->h = h;
    return true;
}

void img_free(Image *im) {
    kfree(im->rgba);
    kfree(im->delays);
    im->rgba = NULL;
    im->delays = NULL;
}

bool img_load(const char *cwd, const char *name, Image *im, char *path, usize pathcap, char *err, int errcap) {
    char p[256];
    if (!img_find(cwd, name, p, sizeof p)) { snprintf(err, errcap, "no picture called %s (looked here and in /Images)", name); return false; }
    if (path) strlcpy(path, p, pathcap);
    FsNode *f = fs_lookup("/", p);
    return img_decode(f->data, f->size, im, err, errcap);
}

// ------------------------------------------------------------------ to screen pixels

void img_fit(int w, int h, int maxw, int maxh, int *ow, int *oh) {
    if (w <= 0 || h <= 0) { *ow = *oh = 1; return; }
    if (w <= maxw && h <= maxh) { *ow = w; *oh = h; return; }
    if ((i64)w * maxh > (i64)h * maxw) { *ow = maxw; *oh = MAX(1, (int)((i64)h * maxw / w)); }
    else { *oh = maxh; *ow = MAX(1, (int)((i64)w * maxh / h)); }
}

static u8 lut[32768];               // 15-bit color -> nearest palette index
static u32 lut_pal_sum;

static void build_lut(void) {
    u32 sum = 0;
    for (int i = 0; i < 256; i++) sum = sum * 31 + g_palette[i];
    if (sum == lut_pal_sum && lut_pal_sum) return;     // rebuilt only when the palette changed
    for (int r = 0; r < 32; r++)
        for (int g = 0; g < 32; g++)
            for (int b = 0; b < 32; b++)
                lut[r << 10 | g << 5 | b] = (u8)gfx_rgb(r * 255 / 31, g * 255 / 31, b * 255 / 31);
    lut_pal_sum = sum;
}

// resizes frame `frame` of the picture to ow x oh (averaging when it shrinks), lays
// it over the color bg (0xRRGGBB) where it is see-through, and dithers it onto the
// palette. Returns ow * oh palette indexes from kmalloc.
u8 *img_render(const Image *im, int frame, int ow, int oh, u32 bg) {
    build_lut();
    frame = CLAMP(frame, 0, im->frames - 1);
    const u8 *src = im->rgba + (usize)frame * im->w * im->h * 4;
    int W = im->w, H = im->h;
    u8 *out = kmalloc((usize)ow * oh);
    int *err = kcalloc(sizeof(int) * 3 * (ow + 2) * 2);   // two rows of error, with a border
    int *x0s = kmalloc(sizeof(int) * (ow + 1));
    if (!out || !err || !x0s) { kfree(out); kfree(err); kfree(x0s); return NULL; }
    for (int x = 0; x <= ow; x++) x0s[x] = (int)((i64)x * W / ow);
    int br = (bg >> 16) & 255, bgc = (bg >> 8) & 255, bb = bg & 255;
    for (int y = 0; y < oh; y++) {
        int sy0 = (int)((i64)y * H / oh), sy1 = (int)((i64)(y + 1) * H / oh);
        if (sy1 <= sy0) sy1 = sy0 + 1;
        int *cur = err + ((y & 1) ? 3 * (ow + 2) : 0), *nxt = err + ((y & 1) ? 0 : 3 * (ow + 2));
        memset(nxt, 0, sizeof(int) * 3 * (ow + 2));
        bool rev = y & 1;                              // serpentine: every other row right to left
        for (int k = 0; k < ow; k++) {
            int x = rev ? ow - 1 - k : k;
            int sx0 = x0s[x], sx1 = x0s[x + 1];
            if (sx1 <= sx0) sx1 = sx0 + 1;
            u32 r = 0, g = 0, b = 0, a = 0, n = 0;
            for (int sy = sy0; sy < sy1 && sy < H; sy++) {
                const u8 *p = src + ((usize)sy * W + sx0) * 4;
                for (int sx = sx0; sx < sx1 && sx < W; sx++, p += 4) {
                    r += p[0] * p[3]; g += p[1] * p[3]; b += p[2] * p[3]; a += p[3]; n++;
                }
            }
            int R, G, B;
            if (!n) { R = br; G = bgc; B = bb; }
            else {
                u32 an = a / n;                           // average cover, 0..255
                R = a ? (int)(r / a) : 0; G = a ? (int)(g / a) : 0; B = a ? (int)(b / a) : 0;
                R = (R * (int)an + br * (255 - (int)an)) / 255;
                G = (G * (int)an + bgc * (255 - (int)an)) / 255;
                B = (B * (int)an + bb * (255 - (int)an)) / 255;
            }
            int *e = cur + 3 * (x + 1);
            R = CLAMP(R + e[0] / 16, 0, 255);
            G = CLAMP(G + e[1] / 16, 0, 255);
            B = CLAMP(B + e[2] / 16, 0, 255);
            u8 idx = lut[(R >> 3) << 10 | (G >> 3) << 5 | (B >> 3)];
            out[(usize)y * ow + x] = idx;
            u32 pc = g_palette[idx];
            int er = R - (int)((pc >> 16) & 255), eg = G - (int)((pc >> 8) & 255), eb = B - (int)(pc & 255);
            int dir = rev ? -1 : 1;
            int *ahead = cur + 3 * (x + 1 + dir);
            int *below = nxt + 3 * (x + 1), *below_back = nxt + 3 * (x + 1 - dir), *below_ahead = nxt + 3 * (x + 1 + dir);
            int ev[3] = { er, eg, eb };
            for (int c = 0; c < 3; c++) {
                ahead[c] += ev[c] * 7;
                below_back[c] += ev[c] * 3;
                below[c] += ev[c] * 5;
                below_ahead[c] += ev[c] * 1;
            }
        }
    }
    kfree(err);
    kfree(x0s);
    return out;
}

// ------------------------------------------------------------------ PrintImg(cat.png); without quotes

static bool fname_char(char c) { return isalnum(c) || c == '_' || c == '.' || c == '/' || c == '-'; }

// "PrintImg(dog.jpg);" is turned into "PrintImg(\"dog.jpg\");" before compiling, when the
// bare word ends in a picture extension. Returns NULL when nothing changes.
char *img_bareword_fix(const char *src) {
    if (!strstr(src, "PrintImg")) return NULL;
    usize n = strlen(src);
    char *out = NULL;
    usize o = 0;
    bool changed = false;
    for (usize i = 0; i < n;) {
        char c = src[i];
        // skip strings, characters and comments
        if (c == '"' || c == '\'') {
            usize j = i + 1;
            while (j < n && src[j] != c && src[j] != '\n') j += src[j] == '\\' ? 2 : 1;
            j = MIN(j + 1, n);
            if (out) { memcpy(out + o, src + i, j - i); o += j - i; }
            i = j;
            continue;
        }
        if (c == '/' && i + 1 < n && (src[i + 1] == '/' || src[i + 1] == '*')) {
            usize j = i + 2;
            if (src[i + 1] == '/') while (j < n && src[j] != '\n') j++;
            else { while (j + 1 < n && !(src[j] == '*' && src[j + 1] == '/')) j++; j = MIN(j + 2, n); }
            if (out) { memcpy(out + o, src + i, j - i); o += j - i; }
            i = j;
            continue;
        }
        if (!strncmp(src + i, "PrintImg", 8) && (i == 0 || !(isalnum(src[i - 1]) || src[i - 1] == '_'))) {
            usize j = i + 8;
            while (j < n && src[j] == ' ') j++;
            if (j < n && src[j] == '(') {
                usize a = j + 1;
                while (a < n && src[a] == ' ') a++;
                usize b = a;
                while (b < n && fname_char(src[b])) b++;
                usize e = b;
                while (e < n && src[e] == ' ') e++;
                char word[200];
                if (b > a && b - a < sizeof word && e < n && (src[e] == ')' || src[e] == ',')) {
                    memcpy(word, src + a, b - a);
                    word[b - a] = 0;
                    if (img_is_image_name(word)) {
                        if (!out) {
                            out = kmalloc(n * 2 + 64);
                            memcpy(out, src, i);
                            o = i;
                        }
                        memcpy(out + o, src + i, a - i); o += a - i;
                        out[o++] = '"';
                        memcpy(out + o, word, b - a); o += b - a;
                        out[o++] = '"';
                        i = b;
                        changed = true;
                        continue;
                    }
                }
            }
        }
        if (out) out[o++] = c;
        i++;
    }
    if (!changed) { kfree(out); return NULL; }
    out[o] = 0;
    return out;
}
