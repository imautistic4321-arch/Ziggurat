// browser.c - ZigBrowse: a text web browser. HTTP and HTTPS (TLS 1.3), redirects,
// chunked transfers, an HTML renderer that word-wraps, clickable links,
// history, and search through DuckDuckGo (one of Firefox's built-in engines,
// and one that still answers browsers without JavaScript).
#include "kernel.h"

#define CW 8
#define LH 9                    // line height
#define MAXCOLS 100
#define TOOLBAR 14
#define STATUSH 10
#define UA "ZigBrowse/1.0 (Ziggurat OS; x86_64; text-only)"

// search engines from Firefox's built-in list that work without JavaScript
static const struct { const char *name, *url; } engines[] = {
    { "DuckDuckGo", "https://lite.duckduckgo.com/lite/?q=" },
    { "Wikipedia", "https://en.wikipedia.org/w/index.php?search=" },
};
static int engine;

typedef struct { u8 ch, fg; u16 link; } BCell;
typedef struct { BCell c[MAXCOLS]; u8 len; } BLine;

typedef struct {
    Window *win;
    char url[512];
    char title[96];
    char status[160];
    char input[512];
    int input_len;
    bool editing;
    BLine *lines;
    int nlines, cap;
    char **links;
    int nlinks, linkcap;
    int top;
    int cols;
    int sel_link;               // keyboard-selected link (1-based, 0 none)
    int hover_link;
    char *history[32];
    int hist_n, hist_pos;
    char *page;                 // raw html of the current page
    int page_len;
} Br;

// ================================================================ URLs

typedef struct {
    bool https;
    char host[128];
    int port;
    char path[400];
} Url;

static bool url_parse(const char *s, Url *u) {
    memset(u, 0, sizeof *u);
    if (!strncasecmp(s, "https://", 8)) { u->https = true; s += 8; }
    else if (!strncasecmp(s, "http://", 7)) s += 7;
    else return false;
    int n = 0;
    while (*s && *s != '/' && *s != ':' && *s != '?' && *s != '#' && n < 127) u->host[n++] = *s++;
    u->host[n] = 0;
    u->port = u->https ? 443 : 80;
    if (*s == ':') {
        s++;
        u->port = (int)strtoll(s, &s, 10);
    }
    if (*s != '/') { u->path[0] = '/'; strlcpy(u->path + 1, s, sizeof u->path - 1); }
    else strlcpy(u->path, s, sizeof u->path);
    char *hash = strchr(u->path, '#');
    if (hash) *hash = 0;
    return u->host[0] != 0;
}

static void url_resolve(const char *base, const char *ref, char *out, int cap) {
    while (*ref == ' ') ref++;
    if (!strncasecmp(ref, "http://", 7) || !strncasecmp(ref, "https://", 8) || !strncasecmp(ref, "zig:", 4)) {
        strlcpy(out, ref, cap);
        return;
    }
    Url b;
    if (!url_parse(base, &b)) {
        strlcpy(out, ref, cap);
        return;
    }
    const char *scheme = b.https ? "https:" : "http:";
    char hostport[160];
    if ((b.https && b.port == 443) || (!b.https && b.port == 80)) strlcpy(hostport, b.host, sizeof hostport);
    else snprintf(hostport, sizeof hostport, "%s:%d", b.host, b.port);
    if (ref[0] == '/' && ref[1] == '/') snprintf(out, cap, "%s%s", scheme, ref);
    else if (ref[0] == '/') snprintf(out, cap, "%s//%s%s", scheme, hostport, ref);
    else if (ref[0] == '?') {
        char p[400];
        strlcpy(p, b.path, sizeof p);
        char *q = strchr(p, '?');
        if (q) *q = 0;
        snprintf(out, cap, "%s//%s%s%s", scheme, hostport, p, ref);
    } else if (ref[0] == '#' || !ref[0]) {
        snprintf(out, cap, "%s//%s%s", scheme, hostport, b.path);
    } else {
        char dir[400];
        strlcpy(dir, b.path, sizeof dir);
        char *q = strchr(dir, '?');
        if (q) *q = 0;
        char *slash = strrchr(dir, '/');
        if (slash) slash[1] = 0;
        snprintf(out, cap, "%s//%s%s%s", scheme, hostport, dir, ref);
    }
}

static int hexv(int c) {
    if (isdigit(c)) return c - '0';
    c = tolower(c);
    return (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
}

static void url_decode(const char *s, char *out, int cap) {
    int o = 0;
    while (*s && o < cap - 1) {
        if (*s == '%' && hexv(s[1]) >= 0 && hexv(s[2]) >= 0) {
            out[o++] = (char)(hexv(s[1]) * 16 + hexv(s[2]));
            s += 3;
        } else if (*s == '+') {
            out[o++] = ' ';
            s++;
        } else {
            out[o++] = *s++;
        }
    }
    out[o] = 0;
}

static void url_encode(const char *s, char *out, int cap) {
    int o = 0;
    static const char *hex = "0123456789ABCDEF";
    for (; *s && o < cap - 4; s++) {
        u8 c = (u8)*s;
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out[o++] = c;
        else if (c == ' ') out[o++] = '+';
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    out[o] = 0;
}

// DuckDuckGo wraps result links in a redirect: go straight to the target
static void unwrap_redirect(char *url, int cap) {
    char *p = strstr(url, "duckduckgo.com/l/?");
    if (!p) return;
    char *u = strstr(p, "uddg=");
    if (!u) return;
    u += 5;
    char enc[512];
    int n = 0;
    while (u[n] && u[n] != '&' && n < 511) { enc[n] = u[n]; n++; }
    enc[n] = 0;
    char dec[512];
    url_decode(enc, dec, sizeof dec);
    strlcpy(url, dec, cap);
}

// ================================================================ HTTP

typedef struct {
    int sock;
    Tls *tls;
} Conn;

static int conn_send(Conn *c, const void *d, int n) { return c->tls ? tls_send(c->tls, d, n) : tcp_send(c->sock, d, n); }
static int conn_recv(Conn *c, void *b, int n) { return c->tls ? tls_recv(c->tls, b, n, 20000) : tcp_recv(c->sock, b, n, 20000); }

static void set_status(Br *b, const char *fmt, ...);
static void render(Br *b);

static char *find_header(char *head, const char *name) {
    usize nl = strlen(name);
    for (char *p = head; p && *p;) {
        if (!strncasecmp(p, name, nl) && p[nl] == ':') {
            p += nl + 1;
            while (*p == ' ') p++;
            return p;
        }
        p = strstr(p, "\r\n");
        if (p) p += 2;
    }
    return NULL;
}

static int dechunk(char *body, int len) {
    int in = 0, out = 0;
    while (in < len) {
        const char *end;
        long sz = (long)strtoll(body + in, &end, 16);
        const char *nl = strstr(body + in, "\r\n");
        if (!nl || sz <= 0) break;
        in = (int)(nl - body) + 2;
        if (in + sz > len) sz = len - in;
        memmove(body + out, body + in, sz);
        out += (int)sz;
        in += (int)sz + 2;
    }
    return out;
}

// fetches url (following redirects); body is a new buffer
static bool http_get(Br *b, const char *start, char **body, int *blen, char *final, int fcap, char *err, int errcap) {
    char url[512];
    strlcpy(url, start, sizeof url);
    for (int hop = 0; hop < 8; hop++) {
        Url u;
        if (!url_parse(url, &u)) { snprintf(err, errcap, "not a web address: %s", url); return false; }
        if (!g_net_up) { snprintf(err, errcap, "no network (%s)", g_net_status); return false; }
        set_status(b, "Looking up %s ...", u.host);
        u32 ip;
        if (!net_resolve(u.host, &ip)) { snprintf(err, errcap, "cannot find %s", u.host); return false; }
        set_status(b, "Connecting to %s (%u.%u.%u.%u) ...", u.host, ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
        Conn c = { -1, NULL };
        c.sock = tcp_connect(ip, (u16)u.port, 8000);
        if (c.sock < 0) { snprintf(err, errcap, "%s did not answer", u.host); return false; }
        if (u.https) {
            set_status(b, "Secure handshake with %s ...", u.host);
            char terr[128];
            c.tls = tls_connect(c.sock, u.host, terr, sizeof terr);
            if (!c.tls) {
                tcp_close(c.sock);
                snprintf(err, errcap, "secure connection failed: %s", terr);
                return false;
            }
        }
        char req[1024];
        int rn = snprintf(req, sizeof req,
                          "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: " UA "\r\n"
                          "Accept: text/html, text/plain, */*;q=0.5\r\nAccept-Encoding: identity\r\n"
                          "Accept-Language: en\r\nConnection: close\r\n\r\n", u.path, u.host);
        conn_send(&c, req, rn);
        int cap = 256 * 1024, len = 0;
        char *buf = kmalloc(cap + 1);
        for (;;) {
            if (len == cap) {
                if (cap >= 6 * 1024 * 1024) break;
                char *nb = kmalloc(cap * 2 + 1);
                memcpy(nb, buf, len);
                kfree(buf);
                buf = nb;
                cap *= 2;
            }
            int r = conn_recv(&c, buf + len, cap - len);
            if (r <= 0) break;
            len += r;
            set_status(b, "Downloading %s ... %d KB", u.host, len / 1024);
        }
        buf[len] = 0;
        tls_close(c.tls);
        tcp_close(c.sock);
        char *hend = strstr(buf, "\r\n\r\n");
        if (!hend) {
            kfree(buf);
            snprintf(err, errcap, "%s sent no answer", u.host);
            return false;
        }
        *hend = 0;
        int code = 0;
        char *sp = strchr(buf, ' ');
        if (sp) code = (int)strtoll(sp + 1, NULL, 10);
        char *loc = find_header(buf, "Location");
        if (code >= 300 && code < 400 && loc) {
            char l[512];
            int n = 0;
            while (loc[n] && loc[n] != '\r' && n < 511) { l[n] = loc[n]; n++; }
            l[n] = 0;
            char next[512];
            url_resolve(url, l, next, sizeof next);
            strlcpy(url, next, sizeof url);
            kfree(buf);
            continue;
        }
        char *te = find_header(buf, "Transfer-Encoding");
        char *body_start = hend + 4;
        int body_len = len - (int)(body_start - buf);
        if (te && !strncasecmp(te, "chunked", 7)) body_len = dechunk(body_start, body_len);
        char *out = kmalloc(body_len + 1);
        memcpy(out, body_start, body_len);
        out[body_len] = 0;
        kfree(buf);
        *body = out;
        *blen = body_len;
        strlcpy(final, url, fcap);
        if (code >= 400) set_status(b, "%s answered %d", u.host, code);
        return true;
    }
    snprintf(err, errcap, "too many redirects");
    return false;
}

// ================================================================ HTML -> lines

typedef struct {
    Br *b;
    BLine cur;
    char word[MAXCOLS];
    u8 wfg[MAXCOLS];
    u16 wlink[MAXCOLS];
    int wlen;
    int indent;
    int fg;
    u16 link;
    bool pre;
    bool space_pending;
    int blank;                  // blank lines already emitted
    int list_depth;
    int list_num[8];
    bool ordered[8];
} Lay;

static void push_line(Lay *L) {
    Br *b = L->b;
    if (b->nlines == b->cap) {
        int nc = b->cap ? b->cap * 2 : 256;
        BLine *nl = kmalloc(sizeof(BLine) * nc);
        if (b->lines) memcpy(nl, b->lines, sizeof(BLine) * b->nlines);
        kfree(b->lines);
        b->lines = nl;
        b->cap = nc;
    }
    b->lines[b->nlines++] = L->cur;
    L->blank = L->cur.len == 0 ? L->blank + 1 : 0;
    L->cur.len = 0;
    for (int i = 0; i < L->indent && i < MAXCOLS / 2; i++) {
        L->cur.c[L->cur.len].ch = ' ';
        L->cur.c[L->cur.len].fg = 0;
        L->cur.c[L->cur.len++].link = 0;
    }
}

static bool line_empty(Lay *L) {
    for (int i = 0; i < L->cur.len; i++) if (L->cur.c[i].ch != ' ') return false;
    return true;
}

static void put_cell(Lay *L, u8 ch, u8 fg, u16 link) {
    if (L->cur.len >= L->b->cols) push_line(L);
    BCell *c = &L->cur.c[L->cur.len++];
    c->ch = ch;
    c->fg = fg;
    c->link = link;
}

static void flush_word(Lay *L) {
    if (!L->wlen) return;
    int cols = L->b->cols;
    int need = L->wlen + (L->space_pending && !line_empty(L) ? 1 : 0);
    // the word would touch the border: start a new line first
    if (L->cur.len + need > cols && !line_empty(L)) push_line(L);
    else if (L->space_pending && !line_empty(L)) put_cell(L, ' ', L->fg, 0);
    for (int i = 0; i < L->wlen; i++) put_cell(L, (u8)L->word[i], L->wfg[i], L->wlink[i]);
    L->wlen = 0;
    L->space_pending = false;
}

static void lay_char(Lay *L, u8 ch) {
    if (L->pre) {
        if (ch == '\n') {
            flush_word(L);
            push_line(L);
            return;
        }
        if (ch == '\t') {
            for (int i = 0; i < 4; i++) put_cell(L, ' ', L->fg, L->link);
            return;
        }
        put_cell(L, ch, (u8)L->fg, L->link);
        return;
    }
    if (ch == ' ' || ch == '\n' || ch == '\t' || ch == '\r') {
        flush_word(L);
        L->space_pending = true;
        return;
    }
    if (L->wlen == MAXCOLS - 1 || L->wlen >= L->b->cols - L->indent - 1) flush_word(L);
    L->word[L->wlen] = (char)ch;
    L->wfg[L->wlen] = (u8)L->fg;
    L->wlink[L->wlen++] = L->link;
}

static void lay_text(Lay *L, const char *s) {
    for (; *s; s++) lay_char(L, (u8)*s);
}

static void block_break(Lay *L, int blank_lines) {
    flush_word(L);
    if (!line_empty(L)) push_line(L);
    while (L->blank < blank_lines) push_line(L);
    L->space_pending = false;
}

// UTF-8 code point -> something the 8x8 font can show
static int map_cp(u32 cp) {
    if (cp < 128) return (int)cp;
    switch (cp) {
    case 0xA0: return ' ';
    case 0x2018: case 0x2019: case 0x2032: return '\'';
    case 0x201C: case 0x201D: case 0x2033: return '"';
    case 0x2013: case 0x2014: case 0x2212: return '-';
    case 0x2026: return 0xFF00 | '.';         // handled by caller as "..."
    case 0x2022: case 0x00B7: return 0x07;
    case 0x00E9: return 0x82; case 0x00E8: return 0x8A; case 0x00EA: return 0x88; case 0x00EB: return 0x89;
    case 0x00E1: return 0xA0; case 0x00E0: return 0x85; case 0x00E2: return 0x83; case 0x00E4: return 0x84;
    case 0x00E5: return 0x86; case 0x00E7: return 0x87; case 0x00ED: return 0xA1; case 0x00EF: return 0x8B;
    case 0x00EE: return 0x8C; case 0x00F3: return 0xA2; case 0x00F2: return 0x95; case 0x00F4: return 0x93;
    case 0x00F6: return 0x94; case 0x00FA: return 0xA3; case 0x00F9: return 0x97; case 0x00FB: return 0x96;
    case 0x00FC: return 0x81; case 0x00F1: return 0xA4; case 0x00D1: return 0xA5; case 0x00C9: return 0x90;
    case 0x00C4: return 0x8E; case 0x00D6: return 0x99; case 0x00DC: return 0x9A; case 0x00DF: return 0xE1;
    case 0x00B0: return 0xF8; case 0x00B1: return 0xF1; case 0x00BD: return 0xAB; case 0x00BC: return 0xAC;
    case 0x00A3: return 0x9C; case 0x00A5: return 0x9D; case 0x00A9: return 'c'; case 0x00AE: return 'r';
    case 0x00AB: return 0xAE; case 0x00BB: return 0xAF; case 0x00BF: return 0xA8; case 0x00A1: return 0xAD;
    case 0x00D7: return 'x'; case 0x00F7: return 0xF6; case 0x03C0: return 0xE3; case 0x03B1: return 0xE0;
    case 0x03B2: return 0xE1; case 0x03BC: return 0xE6; case 0x2192: return 0x1A; case 0x2190: return 0x1B;
    case 0x2191: return 0x18; case 0x2193: return 0x19; case 0x20AC: return 'E';
    }
    return '?';
}

static void lay_cp(Lay *L, u32 cp) {
    int m = map_cp(cp);
    if (m == (0xFF00 | '.')) { lay_text(L, "..."); return; }
    lay_char(L, (u8)m);
}

static void lay_utf8(Lay *L, const char *s, int n) {
    for (int i = 0; i < n;) {
        u8 c = (u8)s[i];
        u32 cp;
        int k;
        if (c < 0x80) { cp = c; k = 1; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; k = 2; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; k = 3; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; k = 4; }
        else { i++; continue; }
        for (int j = 1; j < k && i + j < n; j++) cp = (cp << 6) | (s[i + j] & 0x3F);
        i += k;
        if (cp >= 0x1F000) continue;          // emoji and friends
        lay_cp(L, cp);
    }
}

static const struct { const char *name; u32 cp; } entities[] = {
    { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "nbsp", 0xA0 },
    { "copy", 0xA9 }, { "reg", 0xAE }, { "mdash", 0x2014 }, { "ndash", 0x2013 }, { "hellip", 0x2026 },
    { "lsquo", 0x2018 }, { "rsquo", 0x2019 }, { "ldquo", 0x201C }, { "rdquo", 0x201D }, { "bull", 0x2022 },
    { "middot", 0xB7 }, { "deg", 0xB0 }, { "times", 0xD7 }, { "eacute", 0xE9 }, { "egrave", 0xE8 },
    { "aacute", 0xE1 }, { "agrave", 0xE0 }, { "ouml", 0xF6 }, { "uuml", 0xFC }, { "auml", 0xE4 },
    { "ccedil", 0xE7 }, { "ntilde", 0xF1 }, { "szlig", 0xDF }, { "pound", 0xA3 }, { "euro", 0x20AC },
    { "rarr", 0x2192 }, { "larr", 0x2190 }, { "laquo", 0xAB }, { "raquo", 0xBB }, { "frac12", 0xBD },
};

static void lay_entity(Lay *L, const char *s, int n) {
    char name[16];
    if (n <= 0 || n > 15) { lay_char(L, '&'); return; }
    memcpy(name, s, n);
    name[n] = 0;
    if (name[0] == '#') {
        u32 cp = (name[1] == 'x' || name[1] == 'X') ? (u32)strtoll(name + 2, NULL, 16) : (u32)strtoll(name + 1, NULL, 10);
        if (cp < 0x1F000) lay_cp(L, cp);
        return;
    }
    for (int i = 0; i < COUNT(entities); i++)
        if (!strcmp(entities[i].name, name)) { lay_cp(L, entities[i].cp); return; }
    lay_char(L, '&');
    lay_text(L, name);
    lay_char(L, ';');
}

static u16 add_link(Br *b, const char *href) {
    if (b->nlinks == b->linkcap) {
        int nc = b->linkcap ? b->linkcap * 2 : 64;
        char **nl = kmalloc(sizeof(char *) * nc);
        if (b->links) memcpy(nl, b->links, sizeof(char *) * b->nlinks);
        kfree(b->links);
        b->links = nl;
        b->linkcap = nc;
    }
    char full[512];
    url_resolve(b->url, href, full, sizeof full);
    b->links[b->nlinks++] = kstrdup(full);
    return (u16)b->nlinks;
}

// attribute value from a tag's text
static bool attr(const char *tag, int n, const char *name, char *out, int cap) {
    int nl = (int)strlen(name);
    for (int i = 0; i + nl < n; i++) {
        if (strncasecmp(tag + i, name, nl) || (i && isalnum(tag[i - 1]))) continue;
        int j = i + nl;
        while (j < n && tag[j] == ' ') j++;
        if (j >= n || tag[j] != '=') continue;
        j++;
        while (j < n && tag[j] == ' ') j++;
        char q = (tag[j] == '"' || tag[j] == '\'') ? tag[j++] : 0;
        int o = 0;
        while (j < n && o < cap - 1 && (q ? tag[j] != q : (tag[j] != ' ' && tag[j] != '>'))) {
            if (tag[j] == '&' && !strncmp(tag + j, "&amp;", 5)) { out[o++] = '&'; j += 5; continue; }
            out[o++] = tag[j++];
        }
        out[o] = 0;
        return true;
    }
    return false;
}

static bool tag_is(const char *name, int nlen, const char *t) {
    return (int)strlen(t) == nlen && !strncasecmp(name, t, nlen);
}

static void layout_html(Br *b, const char *html, int len, bool plain) {
    for (int i = 0; i < b->nlinks; i++) kfree(b->links[i]);
    b->nlinks = 0;
    b->nlines = 0;
    b->title[0] = 0;
    b->cols = MIN(MAXCOLS, MAX(20, (b->win->w - 12) / CW));
    Lay L;
    memset(&L, 0, sizeof L);
    L.b = b;
    L.fg = C_BLACK;
    if (plain) {
        L.pre = true;
        lay_utf8(&L, html, len);
        block_break(&L, 0);
        return;
    }
    int skip_depth = 0;
    const char *skip_tag = NULL;
    int fg_stack[16], fgs = 0;
    bool in_title = false;
    int title_len = 0;
    int i = 0;
    while (i < len) {
        char c = html[i];
        if (c == '<') {
            if (!strncmp(html + i, "<!--", 4)) {
                const char *e = strstr(html + i + 4, "-->");
                i = e ? (int)(e - html) + 3 : len;
                continue;
            }
            int j = i + 1;
            while (j < len && html[j] != '>') {
                if (html[j] == '"' || html[j] == '\'') {
                    char q = html[j++];
                    while (j < len && html[j] != q) j++;
                }
                j++;
            }
            const char *tag = html + i + 1;
            int tlen = j - i - 1;
            i = j + 1;
            bool close = tlen > 0 && tag[0] == '/';
            const char *name = tag + (close ? 1 : 0);
            int nlen = 0;
            while (nlen < tlen && (isalnum(name[nlen]) || name[nlen] == '-')) nlen++;
            if (skip_tag) {
                if (close && tag_is(name, nlen, skip_tag) && --skip_depth == 0) skip_tag = NULL;
                else if (!close && tag_is(name, nlen, skip_tag)) skip_depth++;
                // the title lives inside <head>, which is otherwise skipped
                if (!close && tag_is(name, nlen, "title") && !b->title[0]) {
                    const char *e = strstr(html + i, "</title>");
                    if (!e) e = strstr(html + i, "</TITLE>");
                    if (e) {
                        int n = MIN((int)(e - (html + i)), (int)sizeof b->title - 1);
                        for (int k = 0; k < n; k++) {
                            char ch = html[i + k];
                            b->title[title_len++] = (ch == '\n' || ch == '\r' || ch == '\t') ? ' ' : ch;
                        }
                        b->title[title_len] = 0;
                        i = (int)(e - html) + 8;
                    }
                }
                continue;
            }
            static const char *skips[] = { "script", "style", "head", "svg", "template", "iframe", "select", "math" };
            bool skipped = false;
            if (!close)
                for (int k = 0; k < COUNT(skips); k++)
                    if (tag_is(name, nlen, skips[k])) {
                        bool self = tlen > 0 && tag[tlen - 1] == '/';
                        if (!self) { skip_tag = skips[k]; skip_depth = 1; }
                        skipped = true;
                    }
            if (skipped) continue;
            if (tag_is(name, nlen, "title")) {
                in_title = !close;
                if (!close) {
                    // grab the title text directly
                    const char *e = strstr(html + i, "</title>");
                    if (!e) e = strstr(html + i, "</TITLE>");
                    if (e) {
                        int n = MIN((int)(e - (html + i)), (int)sizeof b->title - 1);
                        for (int k = 0; k < n; k++) {
                            char ch = html[i + k];
                            b->title[title_len++] = (ch == '\n' || ch == '\r' || ch == '\t') ? ' ' : ch;
                        }
                        b->title[title_len] = 0;
                        i = (int)(e - html) + 8;
                        in_title = false;
                    }
                }
                continue;
            }
            if (tag_is(name, nlen, "br")) { flush_word(&L); push_line(&L); continue; }
            if (tag_is(name, nlen, "p") || tag_is(name, nlen, "blockquote") || tag_is(name, nlen, "table")) { block_break(&L, 1); continue; }
            if (tag_is(name, nlen, "div") || tag_is(name, nlen, "tr") || tag_is(name, nlen, "section") ||
                tag_is(name, nlen, "article") || tag_is(name, nlen, "header") || tag_is(name, nlen, "footer") ||
                tag_is(name, nlen, "nav") || tag_is(name, nlen, "form") || tag_is(name, nlen, "dt") ||
                tag_is(name, nlen, "dd") || tag_is(name, nlen, "figure") || tag_is(name, nlen, "main") ||
                tag_is(name, nlen, "aside") || tag_is(name, nlen, "h4") || tag_is(name, nlen, "h5") || tag_is(name, nlen, "h6")) {
                block_break(&L, 0);
                if (tag_is(name, nlen, "h4") || tag_is(name, nlen, "h5") || tag_is(name, nlen, "h6")) {
                    if (!close) { if (fgs < 16) fg_stack[fgs++] = L.fg; L.fg = C_GREEN; }
                    else if (fgs) L.fg = fg_stack[--fgs];
                }
                continue;
            }
            if (nlen == 2 && tolower(name[0]) == 'h' && name[1] >= '1' && name[1] <= '3') {
                block_break(&L, 1);
                if (!close) {
                    if (fgs < 16) fg_stack[fgs++] = L.fg;
                    L.fg = name[1] == '1' ? C_RED : name[1] == '2' ? C_PURPLE : C_GREEN;
                } else if (fgs) L.fg = fg_stack[--fgs];
                continue;
            }
            if (tag_is(name, nlen, "ul") || tag_is(name, nlen, "ol")) {
                block_break(&L, 0);
                if (!close && L.list_depth < 7) {
                    L.list_depth++;
                    L.ordered[L.list_depth] = tolower(name[0]) == 'o';
                    L.list_num[L.list_depth] = 0;
                    L.indent = L.list_depth * 2;
                } else if (close && L.list_depth > 0) {
                    L.list_depth--;
                    L.indent = L.list_depth * 2;
                }
                continue;
            }
            if (tag_is(name, nlen, "li") && !close) {
                block_break(&L, 0);
                int d = L.list_depth;
                if (d && L.ordered[d]) {
                    char num[8];
                    snprintf(num, sizeof num, "%d.", ++L.list_num[d]);
                    lay_text(&L, num);
                } else {
                    lay_char(&L, 0x07);
                }
                flush_word(&L);
                L.space_pending = true;
                continue;
            }
            if (tag_is(name, nlen, "hr")) {
                block_break(&L, 0);
                for (int k = 0; k < b->cols - L.indent; k++) put_cell(&L, 0xC4, C_DKGRAY, 0);
                push_line(&L);
                continue;
            }
            if (tag_is(name, nlen, "pre")) {
                block_break(&L, 0);
                L.pre = !close;
                L.fg = close ? C_BLACK : C_GREEN;
                continue;
            }
            if (tag_is(name, nlen, "td") || tag_is(name, nlen, "th")) {
                if (!close) { flush_word(&L); L.space_pending = true; lay_char(&L, ' '); }
                continue;
            }
            if (tag_is(name, nlen, "a")) {
                char href[512];
                if (!close && attr(tag, tlen, "href", href, sizeof href) && strncasecmp(href, "javascript:", 11)) {
                    flush_word(&L);
                    L.link = add_link(b, href);
                    if (fgs < 16) fg_stack[fgs++] = L.fg;
                    L.fg = C_BLUE;
                } else if (close && L.link) {
                    flush_word(&L);
                    L.link = 0;
                    if (fgs) L.fg = fg_stack[--fgs];
                }
                continue;
            }
            if (tag_is(name, nlen, "b") || tag_is(name, nlen, "strong") || tag_is(name, nlen, "em") ||
                tag_is(name, nlen, "i") || tag_is(name, nlen, "code")) {
                if (L.link) continue;
                if (!close) { if (fgs < 16) fg_stack[fgs++] = L.fg; L.fg = tolower(name[0]) == 'c' ? C_GREEN : (tolower(name[0]) == 'b' || tolower(name[0]) == 's') ? C_RED : C_PURPLE; }
                else if (fgs) L.fg = fg_stack[--fgs];
                continue;
            }
            if (tag_is(name, nlen, "img") && !close) {
                char alt[96];
                if (attr(tag, tlen, "alt", alt, sizeof alt) && alt[0]) {
                    int save = L.fg;
                    L.fg = C_DKGRAY;
                    lay_char(&L, '[');
                    lay_utf8(&L, alt, (int)strlen(alt));
                    lay_char(&L, ']');
                    flush_word(&L);
                    L.fg = save;
                }
                continue;
            }
            if (tag_is(name, nlen, "input") && !close) {
                char type[24] = "text", val[64] = "";
                attr(tag, tlen, "type", type, sizeof type);
                attr(tag, tlen, "value", val, sizeof val);
                if (!strcasecmp(type, "hidden")) continue;
                flush_word(&L);
                int save = L.fg;
                L.fg = C_DKGRAY;
                if (!strcasecmp(type, "submit") || !strcasecmp(type, "button")) { lay_char(&L, '['); lay_text(&L, val[0] ? val : "Go"); lay_char(&L, ']'); }
                else lay_text(&L, "[__________]");
                flush_word(&L);
                L.fg = save;
                continue;
            }
            continue;
        }
        if (in_title || skip_tag) { i++; continue; }
        if (c == '&') {
            int j = i + 1;
            while (j < len && j - i < 12 && (isalnum(html[j]) || html[j] == '#')) j++;
            if (j < len && html[j] == ';') {
                lay_entity(&L, html + i + 1, j - i - 1);
                i = j + 1;
            } else {
                lay_char(&L, '&');
                i++;
            }
            continue;
        }
        int j = i;
        while (j < len && html[j] != '<' && html[j] != '&') j++;
        lay_utf8(&L, html + i, j - i);
        i = j;
    }
    block_break(&L, 0);
    // drop runs of blank lines
    int o = 0;
    for (int k = 0; k < b->nlines; k++) {
        bool empty = true;
        for (int m = 0; m < b->lines[k].len; m++) if (b->lines[k].c[m].ch != ' ') { empty = false; break; }
        if (empty && o > 0) {
            bool prev_empty = true;
            for (int m = 0; m < b->lines[o - 1].len; m++) if (b->lines[o - 1].c[m].ch != ' ') { prev_empty = false; break; }
            if (prev_empty) continue;
        }
        b->lines[o++] = b->lines[k];
    }
    b->nlines = o;
}

// ================================================================ start page

static const char *start_page =
    "<title>ZigBrowse start page</title>"
    "<h1>ZigBrowse</h1>"
    "<p>A text web browser written from scratch for Ziggurat: its own e1000 network driver, TCP/IP, "
    "DNS, DHCP and TLS 1.3, all running in ring 0.</p>"
    "<h2>Search</h2>"
    "<p>Click the address bar (or press F6 / Ctrl+L), type what you are looking for and press Enter. "
    "Searches go to DuckDuckGo (its Lite page, made for simple browsers), one of Firefox's built-in "
    "search engines. Ctrl+E switches to Wikipedia search, another Firefox engine. Type an address like "
    "en.wikipedia.org to go to a site.</p>"
    "<h2>Places</h2><ul>"
    "<li><a href=\"https://lite.duckduckgo.com/lite/\">DuckDuckGo Lite</a> (search)</li>"
    "<li><a href=\"https://en.wikipedia.org/wiki/Special:Random\">A random Wikipedia article</a></li>"
    "<li><a href=\"https://en.wikipedia.org/wiki/TempleOS\">TempleOS on Wikipedia</a></li>"
    "<li><a href=\"https://en.wikipedia.org/wiki/Ziggurat\">Ziggurats on Wikipedia</a></li>"
    "<li><a href=\"https://lite.cnn.com/\">CNN Lite</a> (text-only news)</li>"
    "<li><a href=\"https://text.npr.org/\">NPR text edition</a></li>"
    "<li><a href=\"http://frogfind.com/\">FrogFind</a> (a search engine made for old computers)</li>"
    "<li><a href=\"https://example.com/\">example.com</a></li></ul>"
    "<h2>Keys</h2><ul>"
    "<li>Mouse wheel, arrows, PgUp/PgDn, Space: scroll</li>"
    "<li>Click a blue link, or Tab to pick one and Enter to follow it</li>"
    "<li>Backspace or Alt+Left: back. Alt+Right: forward. F5: reload. Ctrl+H: this page</li>"
    "<li>Ctrl+E: switch search engine (DuckDuckGo / Wikipedia)</li></ul>"
    "<p>Pages are shown as text: no JavaScript, no pictures. Certificates are not checked.</p>";

// ================================================================ UI

static void set_status(Br *b, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b->status, sizeof b->status, fmt, ap);
    va_end(ap);
    render(b);
    task_yield();
}

static int content_rows(Br *b) { return MAX(1, (b->win->h - TOOLBAR - STATUSH - 2) / LH); }

static void render(Br *b) {
    Canvas *c = &b->win->canvas;
    g_clear(c, C_WHITE);
    // toolbar
    g_rect(c, 0, 0, c->w, TOOLBAR - 2, C_LTGRAY);
    int x = 2;
    static const char *btns[4] = { "\x1B", "\x1A", "R", "H" };
    for (int i = 0; i < 4; i++) {
        g_rect(c, x, 1, 12, 10, C_BLUE);
        g_text(c, x + 2, 2, btns[i], C_WHITE, -1);
        x += 14;
    }
    int ax = x + 2, aw = c->w - ax - 34;
    g_rect(c, ax, 1, aw, 10, b->editing ? C_WHITE : 254);
    g_box(c, ax, 1, aw, 10, b->editing ? C_RED : C_DKGRAY);
    const char *shown = b->editing ? b->input : b->url;
    int maxc = (aw - 4) / CW;
    int sl = (int)strlen(shown);
    int from = sl > maxc - 1 ? sl - (maxc - 1) : 0;
    int tx = g_textn(c, ax + 2, 2, shown + from, maxc, b->editing ? C_BLACK : C_BLUE, -1);
    if (b->editing) g_rect(c, tx, 2, 2, 8, C_RED);
    g_rect(c, c->w - 30, 1, 28, 10, C_GREEN);
    g_text(c, c->w - 26, 2, "Go", C_WHITE, -1);
    g_hline(c, 0, c->w - 1, TOOLBAR - 2, C_BLUE);
    // page
    int rows = content_rows(b);
    for (int r = 0; r < rows && b->top + r < b->nlines; r++) {
        BLine *l = &b->lines[b->top + r];
        int y = TOOLBAR + r * LH;
        for (int k = 0; k < l->len; k++) {
            BCell *cell = &l->c[k];
            int px = 6 + k * CW;
            bool hot = cell->link && (cell->link == b->sel_link || cell->link == b->hover_link);
            if (hot) g_rect(c, px, y, CW, LH, C_YELLOW);
            if (cell->ch != ' ') g_char(c, px, y, cell->ch, cell->fg, -1);
            if (cell->link) g_hline(c, px, px + CW - 1, y + 8, C_LTBLUE);
        }
    }
    // scroll bar
    if (b->nlines > rows) {
        int bh = c->h - TOOLBAR - STATUSH;
        int th = MAX(6, bh * rows / b->nlines);
        int ty = TOOLBAR + (bh - th) * b->top / MAX(1, b->nlines - rows);
        g_rect(c, c->w - 4, TOOLBAR, 4, bh, 253);
        g_rect(c, c->w - 4, ty, 4, th, C_BLUE);
    }
    // status
    int sy = c->h - STATUSH;
    g_rect(c, 0, sy, c->w, STATUSH, C_BLUE);
    const char *st = b->status;
    char tmp[160];
    if (b->hover_link && b->hover_link <= b->nlinks) {
        snprintf(tmp, sizeof tmp, "%s", b->links[b->hover_link - 1]);
        st = tmp;
    }
    g_textn(c, 3, sy + 1, st, c->w / CW - 1, C_WHITE, -1);
    char t[120];
    snprintf(t, sizeof t, "ZigBrowse - %s", b->title[0] ? b->title : b->url);
    win_set_title(b->win, t);
    snprintf(b->win->tab_name, sizeof b->win->tab_name, "%.14s", b->title[0] ? b->title : "Web");
    c->dirty = true;
}

static void show(Br *b, const char *html, int len, bool plain) {
    layout_html(b, html, len, plain);
    b->top = 0;
    b->sel_link = 0;
    b->hover_link = 0;
}

static void navigate(Br *b, const char *where, bool add_history) {
    char url[512];
    strlcpy(url, where, sizeof url);
    unwrap_redirect(url, sizeof url);
    if (add_history) {
        if (b->hist_pos < b->hist_n - 1) {
            for (int i = b->hist_pos + 1; i < b->hist_n; i++) kfree(b->history[i]);
            b->hist_n = b->hist_pos + 1;
        }
        if (b->hist_n == 32) {
            kfree(b->history[0]);
            memmove(b->history, b->history + 1, sizeof(char *) * 31);
            b->hist_n--;
        }
        b->history[b->hist_n++] = kstrdup(url);
        b->hist_pos = b->hist_n - 1;
    }
    strlcpy(b->url, url, sizeof b->url);
    if (!strncmp(url, "zig:start", 9)) {
        show(b, start_page, (int)strlen(start_page), false);
        snprintf(b->status, sizeof b->status, "%s", g_net_up ? "Ready. Network is up." : "No network yet");
        render(b);
        return;
    }
    char *body = NULL, final[512], err[200];
    int len = 0;
    if (!http_get(b, url, &body, &len, final, sizeof final, err, sizeof err)) {
        char page[400];
        snprintf(page, sizeof page, "<title>Could not load</title><h1>Could not load the page</h1><p>%s</p><p>%s</p>", url, err);
        show(b, page, (int)strlen(page), false);
        snprintf(b->status, sizeof b->status, "%s", err);
        render(b);
        return;
    }
    strlcpy(b->url, final, sizeof b->url);
    if (add_history && b->hist_n) {
        kfree(b->history[b->hist_pos]);
        b->history[b->hist_pos] = kstrdup(final);
    }
    // plain text unless it looks like HTML
    bool html = false;
    for (int i = 0; i < MIN(len, 2048); i++)
        if (body[i] == '<') { html = true; break; }
    kfree(b->page);
    b->page = body;
    b->page_len = len;
    show(b, body, len, !html);
    snprintf(b->status, sizeof b->status, "Done: %d KB, %d links", len / 1024, b->nlinks);
    render(b);
}

static void go_input(Br *b) {
    char *s = b->input;
    while (*s == ' ') s++;
    if (!*s) return;
    char url[512];
    bool looks_url = !strchr(s, ' ') && (strchr(s, '.') || !strncmp(s, "zig:", 4) || !strncasecmp(s, "localhost", 9));
    if (!strncasecmp(s, "http://", 7) || !strncasecmp(s, "https://", 8) || !strncmp(s, "zig:", 4)) strlcpy(url, s, sizeof url);
    else if (looks_url) snprintf(url, sizeof url, "https://%s", s);
    else {
        char q[400];
        url_encode(s, q, sizeof q);
        snprintf(url, sizeof url, "%s%s", engines[engine].url, q);
    }
    b->editing = false;
    navigate(b, url, true);
}

static int link_at(Br *b, int mx, int my) {
    if (my < TOOLBAR || my >= b->win->h - STATUSH) return 0;
    int r = (my - TOOLBAR) / LH + b->top;
    int k = (mx - 6) / CW;
    if (r >= b->nlines || k < 0 || k >= b->lines[r].len) return 0;
    return b->lines[r].c[k].link;
}

static void scroll_to_link(Br *b, int id) {
    for (int r = 0; r < b->nlines; r++)
        for (int k = 0; k < b->lines[r].len; k++)
            if (b->lines[r].c[k].link == id) {
                int rows = content_rows(b);
                if (r < b->top || r >= b->top + rows) b->top = MAX(0, r - rows / 3);
                return;
            }
}

static void follow(Br *b, int id) {
    if (id < 1 || id > b->nlinks) return;
    char url[512];
    strlcpy(url, b->links[id - 1], sizeof url);
    navigate(b, url, true);
}

static void back(Br *b, int dir) {
    int np = b->hist_pos + dir;
    if (np < 0 || np >= b->hist_n) return;
    b->hist_pos = np;
    navigate(b, b->history[np], false);
}

static void start_edit(Br *b) {
    b->editing = true;
    strlcpy(b->input, strncmp(b->url, "zig:", 4) ? b->url : "", sizeof b->input);
    b->input_len = (int)strlen(b->input);
}

static void browser_task(void *arg) {
    Br *b = kcalloc(sizeof *b);
    b->win = win_create(g_cur, "ZigBrowse", -1, -1, 600, 400, WF_RESIZABLE | WF_CLOSE_EV);
    if (!b->win) return;
    strlcpy(b->win->tab_name, "Web", sizeof b->win->tab_name);
    win_focus(b->win);
    char first[512];
    strlcpy(first, arg ? (const char *)arg : "zig:start", sizeof first);
    kfree(arg);
    b->cols = MIN(MAXCOLS, (b->win->w - 12) / CW);
    navigate(b, first, true);
    if (!strcmp(first, "zig:start")) start_edit(b);
    render(b);
    for (;;) {
        Event e;
        bool any = false;
        while (win_poll(b->win, &e)) {
            any = true;
            int rows = content_rows(b), maxtop = MAX(0, b->nlines - rows);
            switch (e.type) {
            case EV_CLOSE:
                return;
            case EV_RESIZE:
                if (b->page) show(b, b->page, b->page_len, false);
                break;
            case EV_WHEEL:
                b->top -= e.wheel * 3;
                break;
            case EV_MMOVE: {
                int l = link_at(b, e.x, e.y);
                if (l != b->hover_link) b->hover_link = l;
                break;
            }
            case EV_MDOWN: {
                if (e.y < TOOLBAR) {
                    if (e.x < 16) back(b, -1);
                    else if (e.x < 30) back(b, 1);
                    else if (e.x < 44) { if (b->hist_n) navigate(b, b->url, false); }
                    else if (e.x < 58) navigate(b, "zig:start", true);
                    else if (e.x >= b->win->w - 30) { if (b->editing) go_input(b); }
                    else start_edit(b);
                    break;
                }
                b->editing = false;
                int l = link_at(b, e.x, e.y);
                if (l && e.key == 1) follow(b, l);
                break;
            }
            case EV_KEY: {
                int k = e.key;
                bool ctrl = e.mods & MOD_CTRL, alt = e.mods & MOD_ALT;
                if (b->editing) {
                    if (k == KEY_ENTER) go_input(b);
                    else if (k == KEY_ESC) b->editing = false;
                    else if (k == KEY_BKSP) { if (b->input_len) b->input[--b->input_len] = 0; }
                    else if (ctrl && (k == 'a' || k == 'u')) { b->input_len = 0; b->input[0] = 0; }
                    else if (k >= 32 && k < 127 && !ctrl && b->input_len < (int)sizeof b->input - 1) {
                        b->input[b->input_len++] = (char)k;
                        b->input[b->input_len] = 0;
                    }
                    break;
                }
                if (k == KEY_F6 || (ctrl && (k == 'l' || k == 'L'))) start_edit(b);
                else if (k == KEY_BKSP || (alt && k == KEY_LEFT)) back(b, -1);
                else if (alt && k == KEY_RIGHT) back(b, 1);
                else if (k == KEY_F5) navigate(b, b->url, false);
                else if (ctrl && (k == 'h' || k == 'H')) navigate(b, "zig:start", true);
                else if (ctrl && (k == 'e' || k == 'E')) {
                    engine = (engine + 1) % COUNT(engines);
                    snprintf(b->status, sizeof b->status, "Search engine: %s (Ctrl+E switches)", engines[engine].name);
                }
                else if (k == KEY_UP) b->top--;
                else if (k == KEY_DOWN) b->top++;
                else if (k == KEY_PGUP) b->top -= rows - 1;
                else if (k == KEY_PGDN || k == ' ') b->top += rows - 1;
                else if (k == KEY_HOME) b->top = 0;
                else if (k == KEY_END) b->top = maxtop;
                else if (k == KEY_TAB && b->nlinks) {
                    b->sel_link += (e.mods & MOD_SHIFT) ? -1 : 1;
                    if (b->sel_link < 1) b->sel_link = b->nlinks;
                    if (b->sel_link > b->nlinks) b->sel_link = 1;
                    scroll_to_link(b, b->sel_link);
                    snprintf(b->status, sizeof b->status, "%s", b->links[b->sel_link - 1]);
                } else if (k == KEY_ENTER && b->sel_link) follow(b, b->sel_link);
                else if (k >= 32 && k < 127 && !ctrl && !alt) {
                    // typing on the page starts a search
                    start_edit(b);
                    b->input[0] = (char)k;
                    b->input[1] = 0;
                    b->input_len = 1;
                }
                break;
            }
            }
            rows = content_rows(b);
            maxtop = MAX(0, b->nlines - rows);
            b->top = CLAMP(b->top, 0, maxtop);
        }
        if (any) render(b);
        task_sleep(any ? 10 : 60);
    }
}

void browser_open(const char *url) {
    char *arg = NULL;
    if (url) {
        arg = kmalloc_sys(512);
        strlcpy(arg, url, 512);
    }
    Task *t = task_create("Web", browser_task, arg, NULL, 512 * 1024);
    if (t && arg) heap_set_owner(arg, t->id);
}
