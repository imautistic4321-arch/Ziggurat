// clay_libc.inc - included by clay_lib.c: the C standard library subset C and
// C++ programs use (stdio, stdlib, string, ctype, math, time), plus the helpers
// behind C++ cout / cin / std::string.

// ------------------------------------------------------------------ stdio: console

static int c_fmt(char *buf, usize cap, i64 *a, int n, int first) { return format_args(buf, cap, a, n, first); }

BI(printf) {
    char buf[4096];
    int len = c_fmt(buf, sizeof buf, a, n, 0);
    term_write(out_term(), buf, MIN((usize)len, sizeof buf - 1));
    return len;
}

BI(puts) {
    Term *t = out_term();
    if (SARG(0)) term_puts(t, SARG(0));
    term_puts(t, "\n");
    return 1;
}

BI(putchar) { char c = (char)ARG(0); term_write(out_term(), &c, 1); return (u8)c; }

// characters typed for getchar / scanf / cin come from one line at a time
static char in_line[512];
static int in_pos = -1, in_owner;

static bool in_fill(void) {
    if (in_owner != g_cur->id) { in_pos = -1; in_owner = g_cur->id; }
    if (in_pos >= 0 && in_line[in_pos]) return true;
    Term *t = out_term();
    if (!term_readline(t, NULL, in_line, sizeof in_line - 2, false)) {
        check_break();
        in_line[0] = 0;
        in_pos = 0;
        return false;
    }
    strlcat(in_line, "\n", sizeof in_line);
    in_pos = 0;
    return true;
}

static int in_getc(void) {
    if (!in_fill()) return -1;
    return (u8)in_line[in_pos++];
}

static void in_skip_space(void) {
    for (;;) {
        if (!in_fill()) return;
        while (in_line[in_pos] && isspace(in_line[in_pos])) in_pos++;
        if (in_line[in_pos]) return;
    }
}

// next whitespace-separated word (empty at end of input)
static int in_word(char *out, int cap) {
    in_skip_space();
    int n = 0;
    if (in_pos < 0) { out[0] = 0; return 0; }
    while (in_line[in_pos] && !isspace(in_line[in_pos]) && n < cap - 1) out[n++] = in_line[in_pos++];
    out[n] = 0;
    return n;
}

BI(getchar) { return in_getc(); }

// scanf("%d %s %f", &a, s, &x): %d %i %u %x write 4 bytes, %ld %lld 8, %f %lf 8, %c 1, %s a string
BI(scanf) {
    const char *f = SARG(0);
    if (!f) return 0;
    int argi = 1, got = 0;
    for (const char *q = f; *q; q++) {
        if (isspace(*q)) { in_skip_space(); continue; }
        if (*q != '%') {
            in_skip_space();
            if (in_pos >= 0 && in_line[in_pos] == *q) in_pos++;
            continue;
        }
        q++;
        int longs = 0;
        while (*q == 'l' || *q == 'h' || *q == 'z' || isdigit(*q)) { if (*q == 'l') longs++; q++; }
        if (*q == '%') continue;
        if (argi >= n) break;
        void *dst = (void *)ARG(argi++);
        char w[256];
        if (*q == 'c') {
            int c = in_getc();
            if (c < 0) break;
            if (dst) *(char *)dst = (char)c;
            got++;
            continue;
        }
        if (!in_word(w, sizeof w)) break;
        if (!dst) continue;
        switch (*q) {
        case 'd': case 'i': case 'u': case 'x': {
            i64 v = strtoll(w, NULL, *q == 'x' ? 16 : *q == 'i' ? 0 : 10);
            if (longs) *(i64 *)dst = v; else *(i32 *)dst = (i32)v;
            break;
        }
        case 'f': case 'e': case 'g': *(double *)dst = strtod(w, NULL); break;
        case 's': strcpy((char *)dst, w); break;
        default: break;
        }
        got++;
    }
    return got;
}

BI(sprintf) {
    char buf[4096];
    int len = c_fmt(buf, sizeof buf, a, n, 1);
    char *d = (char *)ARG(0);
    need_ptr(d, "sprintf");
    len = MIN(len, (int)sizeof buf - 1);
    memcpy(d, buf, len);
    d[len] = 0;
    return len;
}

BI(snprintf) {
    char buf[4096];
    int len = c_fmt(buf, sizeof buf, a, n, 2);
    char *d = (char *)ARG(0);
    i64 cap = ARG(1);
    if (d && cap > 0) {
        int k = (int)MIN((i64)len, cap - 1);
        k = MIN(k, (int)sizeof buf - 1);
        memcpy(d, buf, k);
        d[k] = 0;
    }
    return len;
}

// ------------------------------------------------------------------ stdio: files

#define F_STDIN 1
#define F_STDOUT 2
#define F_STDERR 3

typedef struct {
    char path[256];
    char *buf;
    int len, cap, pos;
    bool writing;
    bool eof;
} CFile;

static bool std_stream(i64 f) { return f >= 1 && f <= 3; }

BI(fopen) {
    const char *path = SARG(0), *mode = SARG(1);
    need_ptr(path, "fopen");
    if (!mode) mode = "r";
    CFile *f = kcalloc(sizeof *f);
    fs_abspath(g_cur->cwd, path, f->path, sizeof f->path);
    FsNode *node = fs_lookup("/", f->path);
    if (mode[0] == 'r') {
        if (!node || node->dir) { kfree(f); return 0; }
        f->len = (int)node->size;
        f->cap = f->len + 1;
        f->buf = kmalloc(f->cap);
        memcpy(f->buf, node->data, f->len);
        f->writing = mode[1] == '+';
    } else {
        f->writing = true;
        f->cap = 4096;
        if (mode[0] == 'a' && node && !node->dir) {
            f->len = (int)node->size;
            f->cap = MAX(4096, f->len * 2);
        }
        f->buf = kmalloc(f->cap);
        if (mode[0] == 'a' && node && !node->dir) memcpy(f->buf, node->data, f->len);
        f->pos = f->len;
    }
    return (i64)f;
}

static void cf_flush(CFile *f) {
    if (f->writing) fs_write("/", f->path, f->buf, (u32)f->len);
}

BI(fclose) {
    i64 h = ARG(0);
    if (!h || std_stream(h)) return 0;
    CFile *f = (CFile *)h;
    cf_flush(f);
    kfree(f->buf);
    kfree(f);
    return 0;
}

BI(fflush) {
    i64 h = n ? ARG(0) : 0;
    if (h && !std_stream(h)) cf_flush((CFile *)h);
    return 0;
}

static void cf_write(i64 h, const char *s, int len) {
    if (std_stream(h)) {
        Term *t = out_term();
        if (h == F_STDERR) term_color(t, C_RED, -1);
        term_write(t, s, len);
        if (h == F_STDERR) term_color(t, C_BLUE, -1);
        return;
    }
    CFile *f = (CFile *)h;
    if (!f) task_raise("writing to a NULL FILE");
    if (f->pos + len >= f->cap) {
        int nc = MAX(f->cap * 2, f->pos + len + 1);
        char *nb = kmalloc(nc);
        memcpy(nb, f->buf, f->len);
        kfree(f->buf);
        f->buf = nb;
        f->cap = nc;
    }
    memcpy(f->buf + f->pos, s, len);
    f->pos += len;
    if (f->pos > f->len) f->len = f->pos;
}

BI(fprintf) {
    char buf[4096];
    int len = c_fmt(buf, sizeof buf, a, n, 1);
    cf_write(ARG(0), buf, MIN(len, (int)sizeof buf - 1));
    return len;
}

BI(fputs) {
    const char *s = SARG(0);
    if (s) cf_write(ARG(1), s, (int)strlen(s));
    return 1;
}

BI(fputc) {
    char c = (char)ARG(0);
    cf_write(ARG(1), &c, 1);
    return (u8)c;
}

static int cf_getc(i64 h) {
    if (h == F_STDIN) return in_getc();
    CFile *f = (CFile *)h;
    if (!f || std_stream(h)) return -1;
    if (f->pos >= f->len) { f->eof = true; return -1; }
    return (u8)f->buf[f->pos++];
}

BI(fgetc) { return cf_getc(ARG(0)); }

BI(fgets) {
    char *d = (char *)ARG(0);
    i64 cap = ARG(1), h = ARG(2);
    need_ptr(d, "fgets");
    int k = 0;
    while (k < cap - 1) {
        int c = cf_getc(h);
        if (c < 0) break;
        d[k++] = (char)c;
        if (c == '\n') break;
    }
    d[k] = 0;
    return k ? (i64)d : 0;
}

BI(fread) {
    u8 *d = (u8 *)ARG(0);
    i64 total = ARG(1) * ARG(2), h = ARG(3);
    if (!d || std_stream(h) || !h) return 0;
    CFile *f = (CFile *)h;
    i64 k = MIN(total, (i64)(f->len - f->pos));
    if (k < 0) k = 0;
    memcpy(d, f->buf + f->pos, k);
    f->pos += (int)k;
    if (k < total) f->eof = true;
    return ARG(1) ? k / ARG(1) : 0;
}

BI(fwrite) {
    const char *d = (const char *)ARG(0);
    i64 total = ARG(1) * ARG(2);
    if (d && total > 0) cf_write(ARG(3), d, (int)total);
    return ARG(2);
}

BI(feof) {
    i64 h = ARG(0);
    if (!h || std_stream(h)) return 0;
    CFile *f = (CFile *)h;
    return f->eof || f->pos >= f->len;
}

BI(remove) { return SARG(0) && fs_remove(g_cur->cwd, SARG(0)) ? 0 : -1; }

// ------------------------------------------------------------------ stdlib / string / ctype

BI(malloc) { void *p = kmalloc((usize)MAX(ARG(0), 1)); return (i64)p; }
BI(calloc) { return (i64)kcalloc((usize)MAX(ARG(0) * ARG(1), 1)); }
BI(c_realloc) {
    void *p = (void *)ARG(0);
    usize sz = (usize)MAX(ARG(1), 1);
    if (p && !heap_valid(p)) task_raise("realloc: not a pointer from malloc");
    void *q = kmalloc(sz);
    if (p) {
        u64 old = ((u64 *)p)[-4] - 32;
        memcpy(q, p, MIN(old, sz));
        kfree(p);
    }
    return (i64)q;
}
BI(free) {
    void *p = (void *)ARG(0);
    if (!p) return 0;
    if (!heap_valid(p)) task_raise("free: this pointer did not come from malloc (or was freed twice)");
    kfree(p);
    return 0;
}
BI(__free0) { void *p = (void *)ARG(0); if (p && heap_valid(p)) kfree(p); return 0; }
BI(memcmp) { return memcmp((void *)ARG(0), (void *)ARG(1), (usize)ARG(2)); }
BI(strncpy) {
    char *d = (char *)ARG(0);
    const char *s = SARG(1);
    i64 k = ARG(2), i = 0;
    need_ptr(d, "strncpy");
    need_ptr(s, "strncpy");
    for (; i < k && s[i]; i++) d[i] = s[i];
    for (; i < k; i++) d[i] = 0;
    return (i64)d;
}
BI(strncmp) { return strncmp(SARG(0), SARG(1), (usize)ARG(2)); }
BI(strncat) {
    char *d = (char *)ARG(0);
    const char *s = SARG(1);
    need_ptr(d, "strncat");
    usize l = strlen(d), k = 0;
    while (s && s[k] && (i64)k < ARG(2)) { d[l + k] = s[k]; k++; }
    d[l + k] = 0;
    return (i64)d;
}
BI(strchr) { need_ptr(SARG(0), "strchr"); return (i64)strchr(SARG(0), (int)ARG(1)); }
BI(strrchr) { need_ptr(SARG(0), "strrchr"); return (i64)strrchr(SARG(0), (int)ARG(1)); }
BI(strstr) { need_ptr(SARG(0), "strstr"); return (i64)strstr(SARG(0), SARG(1) ? SARG(1) : ""); }
BI(atoi) { return SARG(0) ? (i32)strtoll(SARG(0), NULL, 10) : 0; }
BI(atol) { return SARG(0) ? strtoll(SARG(0), NULL, 10) : 0; }
BI(atof) { RET_F(SARG(0) ? strtod(SARG(0), NULL) : 0); }
BI(strtol) {
    const char *end;
    i64 v = strtoll(SARG(0), &end, (int)ARG(2));
    if (ARG(1)) *(const char **)ARG(1) = end;
    return v;
}
BI(strtod) {
    const char *end;
    double v = strtod(SARG(0), &end);
    if (ARG(1)) *(const char **)ARG(1) = end;
    RET_F(v);
}
BI(c_rand) { return (i64)((k_rand() >> 33) & 0x7FFFFFFF); }
BI(c_srand) { k_srand((u64)ARG(0) * 2654435761u + 1); return 0; }
BI(c_time) {
    i64 t = fs_now() + 946684800;            // seconds since 1970
    if (n && ARG(0)) *(i64 *)ARG(0) = t;
    return t;
}
BI(clock) { return (i64)g_ticks; }
BI(c_exit) { task_exit(); }
BI(c_sleep) { u64 end = g_ticks + (u64)MAX(0, ARG(0)) * 1000; while (g_ticks < end) { check_break(); task_sleep(50); } return 0; }
BI(usleep) { task_sleep((u64)MAX(0, ARG(0)) / 1000); return 0; }
BI(c_assert) {
    if (!ARG(0)) task_raise("assertion failed");
    return 0;
}
BI(log10) { RET_F(k_log(FARG(0)) / 2.302585092994046); }
BI(isupper) { return isupper((int)ARG(0)) != 0; }
BI(islower) { int c = (int)ARG(0); return c >= 'a' && c <= 'z'; }
BI(ispunct) { int c = (int)ARG(0); return c > 32 && c < 127 && !isalnum(c); }

// ------------------------------------------------------------------ C++ helpers

BI(__out_int) { char b[32]; int l = snprintf(b, sizeof b, "%lld", ARG(0)); term_write(out_term(), b, l); return 0; }
BI(__out_uint) { char b[32]; int l = snprintf(b, sizeof b, "%llu", (u64)ARG(0)); term_write(out_term(), b, l); return 0; }
BI(__out_ptr) { char b[32]; int l = snprintf(b, sizeof b, "%p", (void *)ARG(0)); term_write(out_term(), b, l); return 0; }
BI(__out_float) { char b[48]; int l = fmt_double(b, sizeof b, FARG(0), 6, 'g'); term_write(out_term(), b, l); return 0; }
BI(__out_char) { char c = (char)ARG(0); term_write(out_term(), &c, 1); return 0; }
BI(__out_str) { if (SARG(0)) term_puts(out_term(), SARG(0)); return 0; }
BI(__cin_int) { char w[64]; in_word(w, sizeof w); return strtoll(w, NULL, 10); }
BI(__cin_float) { char w[64]; in_word(w, sizeof w); RET_F(strtod(w, NULL)); }
BI(__cin_char) { in_skip_space(); return in_getc(); }
BI(__cin_word) { char w[256]; in_word(w, sizeof w); return (i64)kstrdup(w); }
BI(__cin_into) { char w[256]; in_word(w, sizeof w); if (ARG(0)) strcpy((char *)ARG(0), w); return 0; }
BI(__getline) {
    if (!in_fill()) return (i64)kstrdup("");
    char *s = in_line + in_pos;
    int l = (int)strlen(s);
    if (l && s[l - 1] == '\n') l--;
    char *r = kstrndup(s, l);
    in_pos = -1;
    return (i64)r;
}
static const char *nz(const char *s) { return s ? s : ""; }
BI(__strjoin) {
    const char *x = nz(SARG(0)), *y = nz(SARG(1));
    usize lx = strlen(x), ly = strlen(y);
    char *r = kmalloc(lx + ly + 1);
    memcpy(r, x, lx);
    memcpy(r + lx, y, ly + 1);
    return (i64)r;
}
BI(__strjoinc) {
    const char *x = nz(SARG(0));
    usize lx = strlen(x);
    char *r = kmalloc(lx + 2);
    memcpy(r, x, lx);
    r[lx] = (char)ARG(1);
    r[lx + 1] = 0;
    return (i64)r;
}
BI(__strjoinc_l) {
    const char *y = nz(SARG(1));
    usize ly = strlen(y);
    char *r = kmalloc(ly + 2);
    r[0] = (char)ARG(0);
    memcpy(r + 1, y, ly + 1);
    return (i64)r;
}
BI(__strcmp0) { return strcmp(nz(SARG(0)), nz(SARG(1))); }
BI(__strlen0) { return (i64)strlen(nz(SARG(0))); }
BI(__strfind) {
    const char *s = nz(SARG(0));
    i64 what = ARG(1);
    const char *r;
    if (what >= 0 && what < 256) r = strchr(s, (int)what);
    else r = strstr(s, (const char *)what);
    return r ? r - s : -1;
}
BI(to_string) {
    char b[32];
    snprintf(b, sizeof b, "%lld", ARG(0));
    return (i64)kstrdup(b);
}
BI(stoi) { return SARG(0) ? strtoll(SARG(0), NULL, 10) : 0; }
BI(stod) { RET_F(SARG(0) ? strtod(SARG(0), NULL) : 0); }
