// lib.c - memory and string helpers, number parsing, printf-style formatting.
#include "kernel.h"

void *memset(void *d, int c, usize n) {
    u8 *p = d;
    if (n >= 16 && !((u64)p & 7)) {
        u64 v = (u8)c * 0x0101010101010101ull;
        u64 *q = (u64 *)p;
        while (n >= 8) { *q++ = v; n -= 8; }
        p = (u8 *)q;
    }
    while (n--) *p++ = (u8)c;
    return d;
}

void *memcpy(void *d, const void *s, usize n) {
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) :: "memory");
    return d;
}

void *memmove(void *d, const void *s, usize n) {
    u8 *dp = d;
    const u8 *sp = s;
    if (dp == sp || !n) return d;
    if (dp < sp || dp >= sp + n) {
        u8 *dd = dp;
        __asm__ volatile("rep movsb" : "+D"(dd), "+S"(sp), "+c"(n) :: "memory");
    } else {
        dp += n - 1;
        sp += n - 1;
        __asm__ volatile("std; rep movsb; cld" : "+D"(dp), "+S"(sp), "+c"(n) :: "memory");
    }
    return d;
}

int memcmp(const void *a, const void *b, usize n) {
    const u8 *x = a, *y = b;
    for (usize i = 0; i < n; i++)
        if (x[i] != y[i]) return x[i] - y[i];
    return 0;
}

usize strlen(const char *s) {
    usize n = 0;
    while (s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (u8)*a - (u8)*b;
}

int strncmp(const char *a, const char *b, usize n) {
    for (usize i = 0; i < n; i++) {
        if (a[i] != b[i] || !a[i]) return (u8)a[i] - (u8)b[i];
    }
    return 0;
}

int strcasecmp(const char *a, const char *b) {
    while (*a && tolower(*a) == tolower(*b)) { a++; b++; }
    return tolower((u8)*a) - tolower((u8)*b);
}

int strncasecmp(const char *a, const char *b, usize n) {
    for (usize i = 0; i < n; i++) {
        int x = tolower((u8)a[i]), y = tolower((u8)b[i]);
        if (x != y || !x) return x - y;
    }
    return 0;
}

char *strcpy(char *d, const char *s) {
    char *r = d;
    while ((*d++ = *s++)) {}
    return r;
}

usize strlcpy(char *d, const char *s, usize cap) {
    usize n = strlen(s);
    if (cap) {
        usize c = n < cap - 1 ? n : cap - 1;
        memcpy(d, s, c);
        d[c] = 0;
    }
    return n;
}

usize strlcat(char *d, const char *s, usize cap) {
    usize l = strlen(d);
    if (l >= cap) return l + strlen(s);
    return l + strlcpy(d + l, s, cap - l);
}

char *strchr(const char *s, int c) {
    for (; *s; s++) if (*s == (char)c) return (char *)s;
    return c ? NULL : (char *)s;
}

char *strrchr(const char *s, int c) {
    const char *r = NULL;
    for (; *s; s++) if (*s == (char)c) r = s;
    return c ? (char *)r : (char *)s;
}

char *strstr(const char *h, const char *n) {
    usize ln = strlen(n);
    if (!ln) return (char *)h;
    for (; *h; h++) if (*h == *n && !strncmp(h, n, ln)) return (char *)h;
    return NULL;
}

char *kstrdup(const char *s) { return kstrndup(s, strlen(s)); }

char *kstrndup(const char *s, usize n) {
    char *d = kmalloc(n + 1);
    if (!d) return NULL;
    memcpy(d, s, n);
    d[n] = 0;
    return d;
}

int isdigit(int c) { return c >= '0' && c <= '9'; }
int isalpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
int isalnum(int c) { return isdigit(c) || isalpha(c); }
int isspace(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int isupper(int c) { return c >= 'A' && c <= 'Z'; }
int tolower(int c) { return isupper(c) ? c + 32 : c; }
int toupper(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }

bool str_ends_with(const char *s, const char *suffix) {
    usize a = strlen(s), b = strlen(suffix);
    return a >= b && !strcasecmp(s + a - b, suffix);
}

static int digit_val(int c) {
    if (isdigit(c)) return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 99;
}

i64 strtoll(const char *s, const char **end, int base) {
    while (isspace(*s)) s++;
    bool neg = false;
    if (*s == '-' || *s == '+') neg = *s++ == '-';
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { s += 2; base = 16; }
    else if ((base == 0 || base == 2) && s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) { s += 2; base = 2; }
    else if (base == 0) base = 10;
    u64 v = 0;
    while (digit_val(*s) < base) v = v * base + digit_val(*s++);
    if (end) *end = s;
    return neg ? -(i64)v : (i64)v;
}

double strtod(const char *s, const char **end) {
    while (isspace(*s)) s++;
    bool neg = false;
    if (*s == '-' || *s == '+') neg = *s++ == '-';
    double v = 0;
    while (isdigit(*s)) v = v * 10 + (*s++ - '0');
    if (*s == '.') {
        s++;
        double f = 0.1;
        while (isdigit(*s)) { v += (*s++ - '0') * f; f *= 0.1; }
    }
    if ((*s == 'e' || *s == 'E') && (isdigit(s[1]) || ((s[1] == '-' || s[1] == '+') && isdigit(s[2])))) {
        s++;
        bool eneg = false;
        if (*s == '-' || *s == '+') eneg = *s++ == '-';
        int e = 0;
        while (isdigit(*s)) e = e * 10 + (*s++ - '0');
        double p = 1;
        while (e--) p *= 10;
        v = eneg ? v / p : v * p;
    }
    if (end) *end = s;
    return neg ? -v : v;
}

// ------------------------------------------------------------------ formatting

typedef struct {
    char *buf;
    usize cap, len;
} Out;

static void put(Out *o, char c) {
    if (o->len + 1 < o->cap) o->buf[o->len] = c;
    o->len++;
}

static void puts_n(Out *o, const char *s, usize n) {
    for (usize i = 0; i < n; i++) put(o, s[i]);
}

static void pad(Out *o, char c, int n) {
    while (n-- > 0) put(o, c);
}

static u64 next_int(FmtArgs *a) {
    if (a->ap) return va_arg(*a->ap, u64);
    return a->i < a->n ? (u64)a->arr[a->i++] : 0;
}

static double next_double(FmtArgs *a) {
    if (a->ap) return va_arg(*a->ap, double);
    if (a->i >= a->n) return 0;
    union { i64 i; double d; } u = { a->arr[a->i++] };
    return u.d;
}

int fmt_double(char *buf, usize cap, double v, int prec, char style) {
    Out o = { buf, cap, 0 };
    union { double d; u64 u; } bits = { v };
    if (((bits.u >> 52) & 0x7FF) == 0x7FF) {
        puts_n(&o, (bits.u & 0xFFFFFFFFFFFFFull) ? "nan" : (bits.u >> 63) ? "-inf" : "inf",
               (bits.u & 0xFFFFFFFFFFFFFull) ? 3 : (bits.u >> 63) ? 4 : 3);
        if (cap) buf[o.len < cap ? o.len : cap - 1] = 0;
        return (int)o.len;
    }
    if (prec < 0) prec = 6;
    if (prec > 15) prec = 15;
    bool neg = v < 0;
    if (neg) v = -v;
    bool trim = false;
    if (style == 'g') {
        if (v != 0 && (v < 1e-4 || v >= 1e15)) style = 'e';
        else {
            style = 'f';
            int digits = 0;
            double t = v;
            while (t >= 10) { t /= 10; digits++; }
            prec = prec - 1 - digits;
            if (prec < 0) prec = 0;
            trim = true;
        }
    }
    int exp10 = 0;
    if (style == 'e' && v != 0) {
        while (v >= 10) { v /= 10; exp10++; }
        while (v < 1) { v *= 10; exp10--; }
    }
    if (v >= 1e18) {   // too big for the fixed path: fall back to exponent form
        while (v >= 10) { v /= 10; exp10++; }
        style = 'e';
    }
    double scale = 1;
    for (int i = 0; i < prec; i++) scale *= 10;
    double r = v * scale + 0.5;
    u64 whole = (u64)(r / scale);
    u64 frac = (u64)(r - (double)whole * scale);
    if ((double)frac >= scale) { whole++; frac = 0; }
    if (style == 'e' && whole >= 10) { whole /= 10; exp10++; }
    char tmp[32];
    int n = 0;
    do { tmp[n++] = '0' + whole % 10; whole /= 10; } while (whole);
    if (neg) put(&o, '-');
    while (n) put(&o, tmp[--n]);
    if (prec > 0) {
        char fd[20];
        for (int i = prec - 1; i >= 0; i--) { fd[i] = '0' + frac % 10; frac /= 10; }
        int keep = prec;
        if (trim) while (keep > 0 && fd[keep - 1] == '0') keep--;
        if (keep > 0) {
            put(&o, '.');
            puts_n(&o, fd, keep);
        }
    }
    if (style == 'e') {
        put(&o, 'e');
        put(&o, exp10 < 0 ? '-' : '+');
        int e = exp10 < 0 ? -exp10 : exp10;
        if (e >= 100) put(&o, '0' + e / 100);
        put(&o, '0' + (e / 10) % 10);
        put(&o, '0' + e % 10);
    }
    if (cap) buf[o.len < cap ? o.len : cap - 1] = 0;
    return (int)o.len;
}

int fmt_format(char *buf, usize cap, const char *fmt, FmtArgs *args) {
    Out o = { buf, cap, 0 };
    for (const char *p = fmt; *p; p++) {
        if (*p != '%') { put(&o, *p); continue; }
        p++;
        bool left = false, zero = false, plus = false, space = false, alt = false;
        for (;; p++) {
            if (*p == '-') left = true;
            else if (*p == '0') zero = true;
            else if (*p == '+') plus = true;
            else if (*p == ' ') space = true;
            else if (*p == '#') alt = true;
            else break;
        }
        int width = 0, prec = -1;
        if (*p == '*') { width = (int)next_int(args); p++; }
        else while (isdigit(*p)) width = width * 10 + (*p++ - '0');
        if (width < 0) { left = true; width = -width; }
        if (*p == '.') {
            p++;
            prec = 0;
            if (*p == '*') { prec = (int)next_int(args); p++; }
            else while (isdigit(*p)) prec = prec * 10 + (*p++ - '0');
        }
        int lng = 0;
        while (*p == 'l' || *p == 'h' || *p == 'z' || *p == 'j' || *p == 't') { if (*p == 'l') lng++; p++; }
        char tmp[80];
        const char *s = tmp;
        int len = 0;
        char sign = 0;
        switch (*p) {
        case 'd': case 'i': {
            i64 v = (i64)next_int(args);
            if (!args->ap || lng) {} else v = (int)v;
            u64 u = v < 0 ? -(u64)v : (u64)v;
            if (v < 0) sign = '-';
            else if (plus) sign = '+';
            else if (space) sign = ' ';
            char r[24];
            int n = 0;
            do { r[n++] = '0' + u % 10; u /= 10; } while (u);
            while (n) tmp[len++] = r[--n];
            break;
        }
        case 'u': case 'x': case 'X': case 'o': case 'b': case 'p': {
            u64 u = next_int(args);
            if (args->ap && !lng && *p != 'p') u = (u32)u;
            int base = (*p == 'u') ? 10 : (*p == 'o') ? 8 : (*p == 'b') ? 2 : 16;
            const char *dig = (*p == 'X') ? "0123456789ABCDEF" : "0123456789abcdef";
            if (*p == 'p' || (alt && base == 16)) { tmp[len++] = '0'; tmp[len++] = 'x'; }
            char r[70];
            int n = 0;
            do { r[n++] = dig[u % base]; u /= base; } while (u);
            while (n) tmp[len++] = r[--n];
            break;
        }
        case 'c':
            tmp[0] = (char)next_int(args);
            len = 1;
            break;
        case 's': {
            s = (const char *)next_int(args);
            if (!s) s = "(null)";
            len = 0;
            while (s[len] && (prec < 0 || len < prec)) len++;
            break;
        }
        case 'f': case 'F': case 'e': case 'g': {
            double v = next_double(args);
            if (v >= 0 && plus) sign = '+';
            len = fmt_double(tmp, sizeof tmp, v, prec, *p == 'F' ? 'f' : *p);
            if (len >= (int)sizeof tmp) len = sizeof tmp - 1;
            break;
        }
        case '%':
            tmp[0] = '%';
            len = 1;
            break;
        case 0:
            p--;
            continue;
        default:
            tmp[0] = '%';
            tmp[1] = *p;
            len = 2;
            break;
        }
        int total = len + (sign ? 1 : 0);
        if (!left && !zero) pad(&o, ' ', width - total);
        if (sign) put(&o, sign);
        if (!left && zero) pad(&o, '0', width - total);
        puts_n(&o, s, len);
        if (left) pad(&o, ' ', width - total);
    }
    if (cap) buf[o.len < cap ? o.len : cap - 1] = 0;
    return (int)o.len;
}

int vsnprintf(char *buf, usize cap, const char *fmt, va_list ap) {
    va_list cp;
    va_copy(cp, ap);
    FmtArgs a = { &cp, NULL, 0, 0 };
    int n = fmt_format(buf, cap, fmt, &a);
    va_end(cp);
    return n;
}

int snprintf(char *buf, usize cap, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    return n;
}
