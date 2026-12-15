// tls.c - a TLS 1.3 client for HTTPS: X25519 key exchange, ChaCha20-Poly1305,
// SHA-256 / HKDF key schedule. Certificates are NOT verified (there is no
// certificate store in Ziggurat), so this protects against eavesdropping but
// not against an active attacker.
#include "kernel.h"

// ================================================================ SHA-256

typedef struct {
    u32 h[8];
    u8 buf[64];
    u64 len;
    int n;
} Sha256;

static const u32 K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha_block(Sha256 *s, const u8 *p) {
    u32 w[64];
    for (int i = 0; i < 16; i++) w[i] = ((u32)p[i * 4] << 24) | ((u32)p[i * 4 + 1] << 16) | ((u32)p[i * 4 + 2] << 8) | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        u32 s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        u32 s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    u32 a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 64; i++) {
        u32 t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
        u32 t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
    s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha_init(Sha256 *s) {
    static const u32 iv[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy(s->h, iv, sizeof iv);
    s->len = 0;
    s->n = 0;
}

static void sha_update(Sha256 *s, const void *data, usize len) {
    const u8 *p = data;
    s->len += len;
    while (len) {
        int k = MIN((usize)(64 - s->n), len);
        memcpy(s->buf + s->n, p, k);
        s->n += k;
        p += k;
        len -= k;
        if (s->n == 64) {
            sha_block(s, s->buf);
            s->n = 0;
        }
    }
}

static void sha_final(Sha256 *s, u8 out[32]) {
    u64 bits = s->len * 8;
    u8 pad = 0x80;
    sha_update(s, &pad, 1);
    u8 z = 0;
    while (s->n != 56) sha_update(s, &z, 1);
    u8 l[8];
    for (int i = 0; i < 8; i++) l[i] = (u8)(bits >> (56 - 8 * i));
    sha_update(s, l, 8);
    for (int i = 0; i < 8; i++) {
        out[i * 4] = (u8)(s->h[i] >> 24);
        out[i * 4 + 1] = (u8)(s->h[i] >> 16);
        out[i * 4 + 2] = (u8)(s->h[i] >> 8);
        out[i * 4 + 3] = (u8)s->h[i];
    }
}

static void sha256(const void *d, usize n, u8 out[32]) {
    Sha256 s;
    sha_init(&s);
    sha_update(&s, d, n);
    sha_final(&s, out);
}

static void hmac(const u8 *key, int klen, const u8 *msg, int mlen, u8 out[32]) {
    u8 k[64] = { 0 }, ipad[64], opad[64], inner[32];
    if (klen > 64) sha256(key, klen, k);
    else memcpy(k, key, klen);
    for (int i = 0; i < 64; i++) {
        ipad[i] = k[i] ^ 0x36;
        opad[i] = k[i] ^ 0x5c;
    }
    Sha256 s;
    sha_init(&s);
    sha_update(&s, ipad, 64);
    sha_update(&s, msg, mlen);
    sha_final(&s, inner);
    sha_init(&s);
    sha_update(&s, opad, 64);
    sha_update(&s, inner, 32);
    sha_final(&s, out);
}

static void hkdf_extract(const u8 *salt, int slen, const u8 *ikm, int ilen, u8 out[32]) {
    hmac(salt, slen, ikm, ilen, out);
}

static void expand_label(const u8 *secret, const char *label, const u8 *ctx, int clen, u8 *out, int olen) {
    u8 info[128];
    int ll = (int)strlen(label);
    int n = 0;
    info[n++] = (u8)(olen >> 8);
    info[n++] = (u8)olen;
    info[n++] = (u8)(6 + ll);
    memcpy(info + n, "tls13 ", 6);
    n += 6;
    memcpy(info + n, label, ll);
    n += ll;
    info[n++] = (u8)clen;
    memcpy(info + n, ctx, clen);
    n += clen;
    info[n++] = 1;                       // T(1); olen <= 32 always here
    u8 t[32];
    hmac(secret, 32, info, n, t);
    memcpy(out, t, olen);
}

// ================================================================ X25519 (after TweetNaCl)

typedef i64 gf[16];
static const gf C121665 = { 0xDB41, 1 };

static void car25519(gf o) {
    for (int i = 0; i < 16; i++) {
        o[i] += (1LL << 16);
        i64 c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c << 16;
    }
}

static void sel25519(gf p, gf q, int b) {
    i64 c = ~(i64)(b - 1);
    for (int i = 0; i < 16; i++) {
        i64 t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

static void pack25519(u8 *o, const gf n) {
    gf m, t;
    for (int i = 0; i < 16; i++) t[i] = n[i];
    car25519(t);
    car25519(t);
    car25519(t);
    for (int j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; i++) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        sel25519(t, m, 1 - b);
    }
    for (int i = 0; i < 16; i++) {
        o[2 * i] = (u8)(t[i] & 0xff);
        o[2 * i + 1] = (u8)(t[i] >> 8);
    }
}

static void unpack25519(gf o, const u8 *n) {
    for (int i = 0; i < 16; i++) o[i] = n[2 * i] + ((i64)n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}

static void fA(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void fZ(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }

static void fM(gf o, const gf a, const gf b) {
    i64 t[31];
    for (int i = 0; i < 31; i++) t[i] = 0;
    for (int i = 0; i < 16; i++)
        for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++) o[i] = t[i];
    car25519(o);
    car25519(o);
}

static void fS(gf o, const gf a) { fM(o, a, a); }

static void inv25519(gf o, const gf in) {
    gf c;
    for (int a = 0; a < 16; a++) c[a] = in[a];
    for (int a = 253; a >= 0; a--) {
        fS(c, c);
        if (a != 2 && a != 4) fM(c, c, in);
    }
    for (int a = 0; a < 16; a++) o[a] = c[a];
}

static void x25519(u8 *q, const u8 *n, const u8 *p) {
    u8 z[32];
    i64 x[80];
    gf a, b, c, d, e, f;
    for (int i = 0; i < 31; i++) z[i] = n[i];
    z[31] = (n[31] & 127) | 64;
    z[0] &= 248;
    unpack25519(x, p);
    for (int i = 0; i < 16; i++) {
        b[i] = x[i];
        d[i] = a[i] = c[i] = 0;
    }
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; --i) {
        int r = (z[i >> 3] >> (i & 7)) & 1;
        sel25519(a, b, r);
        sel25519(c, d, r);
        fA(e, a, c);
        fZ(a, a, c);
        fA(c, b, d);
        fZ(b, b, d);
        fS(d, e);
        fS(f, a);
        fM(a, c, a);
        fM(c, b, e);
        fA(e, a, c);
        fZ(a, a, c);
        fS(b, a);
        fZ(c, d, f);
        fM(a, c, C121665);
        fA(a, a, d);
        fM(c, c, a);
        fM(a, d, f);
        fM(d, b, x);
        fS(b, e);
        sel25519(a, b, r);
        sel25519(c, d, r);
    }
    for (int i = 0; i < 16; i++) {
        x[i + 16] = a[i];
        x[i + 32] = c[i];
        x[i + 48] = b[i];
        x[i + 64] = d[i];
    }
    inv25519(x + 32, x + 32);
    fM(x + 16, x + 16, x + 32);
    pack25519(q, x + 16);
}

// ================================================================ ChaCha20-Poly1305

static u32 le32(const u8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }
static void put_le32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

#define ROTL(a, b) (((a) << (b)) | ((a) >> (32 - (b))))
#define QR(a, b, c, d) \
    a += b; d ^= a; d = ROTL(d, 16); \
    c += d; b ^= c; b = ROTL(b, 12); \
    a += b; d ^= a; d = ROTL(d, 8);  \
    c += d; b ^= c; b = ROTL(b, 7);

static void chacha_block(const u8 key[32], u32 counter, const u8 nonce[12], u8 out[64]) {
    u32 s[16], x[16];
    s[0] = 0x61707865; s[1] = 0x3320646e; s[2] = 0x79622d32; s[3] = 0x6b206574;
    for (int i = 0; i < 8; i++) s[4 + i] = le32(key + i * 4);
    s[12] = counter;
    for (int i = 0; i < 3; i++) s[13 + i] = le32(nonce + i * 4);
    for (int i = 0; i < 16; i++) x[i] = s[i];
    for (int i = 0; i < 10; i++) {
        QR(x[0], x[4], x[8], x[12]) QR(x[1], x[5], x[9], x[13]) QR(x[2], x[6], x[10], x[14]) QR(x[3], x[7], x[11], x[15])
        QR(x[0], x[5], x[10], x[15]) QR(x[1], x[6], x[11], x[12]) QR(x[2], x[7], x[8], x[13]) QR(x[3], x[4], x[9], x[14])
    }
    for (int i = 0; i < 16; i++) put_le32(out + i * 4, x[i] + s[i]);
}

static void chacha_xor(const u8 key[32], u32 counter, const u8 nonce[12], u8 *data, int len) {
    u8 ks[64];
    for (int off = 0; off < len; off += 64) {
        chacha_block(key, counter++, nonce, ks);
        int n = MIN(64, len - off);
        for (int i = 0; i < n; i++) data[off + i] ^= ks[i];
    }
}

typedef struct {
    u32 r[5], s[4], h[5];
    u8 buf[16];
    int n;
} Poly;

static void poly_init(Poly *p, const u8 key[32]) {
    p->r[0] = le32(key + 0) & 0x3ffffff;
    p->r[1] = (le32(key + 3) >> 2) & 0x3ffff03;
    p->r[2] = (le32(key + 6) >> 4) & 0x3ffc0ff;
    p->r[3] = (le32(key + 9) >> 6) & 0x3f03fff;
    p->r[4] = (le32(key + 12) >> 8) & 0x00fffff;
    for (int i = 0; i < 4; i++) p->s[i] = le32(key + 16 + i * 4);
    for (int i = 0; i < 5; i++) p->h[i] = 0;
    p->n = 0;
}

static void poly_blocks(Poly *p, const u8 *m, int final_partial) {
    u32 r0 = p->r[0], r1 = p->r[1], r2 = p->r[2], r3 = p->r[3], r4 = p->r[4];
    u32 s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    u32 h0 = p->h[0], h1 = p->h[1], h2 = p->h[2], h3 = p->h[3], h4 = p->h[4];
    u32 hibit = final_partial ? 0 : (1u << 24);
    h0 += le32(m + 0) & 0x3ffffff;
    h1 += (le32(m + 3) >> 2) & 0x3ffffff;
    h2 += (le32(m + 6) >> 4) & 0x3ffffff;
    h3 += (le32(m + 9) >> 6) & 0x3ffffff;
    h4 += (le32(m + 12) >> 8) | hibit;
    u64 d0 = (u64)h0 * r0 + (u64)h1 * s4 + (u64)h2 * s3 + (u64)h3 * s2 + (u64)h4 * s1;
    u64 d1 = (u64)h0 * r1 + (u64)h1 * r0 + (u64)h2 * s4 + (u64)h3 * s3 + (u64)h4 * s2;
    u64 d2 = (u64)h0 * r2 + (u64)h1 * r1 + (u64)h2 * r0 + (u64)h3 * s4 + (u64)h4 * s3;
    u64 d3 = (u64)h0 * r3 + (u64)h1 * r2 + (u64)h2 * r1 + (u64)h3 * r0 + (u64)h4 * s4;
    u64 d4 = (u64)h0 * r4 + (u64)h1 * r3 + (u64)h2 * r2 + (u64)h3 * r1 + (u64)h4 * r0;
    u32 c;
    c = (u32)(d0 >> 26); h0 = (u32)d0 & 0x3ffffff;
    d1 += c; c = (u32)(d1 >> 26); h1 = (u32)d1 & 0x3ffffff;
    d2 += c; c = (u32)(d2 >> 26); h2 = (u32)d2 & 0x3ffffff;
    d3 += c; c = (u32)(d3 >> 26); h3 = (u32)d3 & 0x3ffffff;
    d4 += c; c = (u32)(d4 >> 26); h4 = (u32)d4 & 0x3ffffff;
    h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffff;
    h1 += c;
    p->h[0] = h0; p->h[1] = h1; p->h[2] = h2; p->h[3] = h3; p->h[4] = h4;
}

static void poly_update(Poly *p, const u8 *m, int len) {
    while (len > 0) {
        int k = MIN(16 - p->n, len);
        memcpy(p->buf + p->n, m, k);
        p->n += k;
        m += k;
        len -= k;
        if (p->n == 16) {
            poly_blocks(p, p->buf, 0);
            p->n = 0;
        }
    }
}

static void poly_final(Poly *p, u8 tag[16]) {
    if (p->n) {
        p->buf[p->n] = 1;
        for (int i = p->n + 1; i < 16; i++) p->buf[i] = 0;
        poly_blocks(p, p->buf, 1);
    }
    u32 h0 = p->h[0], h1 = p->h[1], h2 = p->h[2], h3 = p->h[3], h4 = p->h[4], c;
    c = h1 >> 26; h1 &= 0x3ffffff;
    h2 += c; c = h2 >> 26; h2 &= 0x3ffffff;
    h3 += c; c = h3 >> 26; h3 &= 0x3ffffff;
    h4 += c; c = h4 >> 26; h4 &= 0x3ffffff;
    h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffff;
    h1 += c;
    u32 g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3ffffff;
    u32 g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffff;
    u32 g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffff;
    u32 g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffff;
    u32 g4 = h4 + c - (1u << 26);
    u32 mask = (g4 >> 31) - 1;
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    h0 = (h0 & mask) | g0;
    h1 = (h1 & mask) | g1;
    h2 = (h2 & mask) | g2;
    h3 = (h3 & mask) | g3;
    h4 = (h4 & mask) | g4;
    h0 = h0 | (h1 << 26);
    h1 = (h1 >> 6) | (h2 << 20);
    h2 = (h2 >> 12) | (h3 << 14);
    h3 = (h3 >> 18) | (h4 << 8);
    u64 f = (u64)h0 + p->s[0]; h0 = (u32)f;
    f = (u64)h1 + p->s[1] + (f >> 32); h1 = (u32)f;
    f = (u64)h2 + p->s[2] + (f >> 32); h2 = (u32)f;
    f = (u64)h3 + p->s[3] + (f >> 32); h3 = (u32)f;
    put_le32(tag, h0);
    put_le32(tag + 4, h1);
    put_le32(tag + 8, h2);
    put_le32(tag + 12, h3);
}

static void aead_tag(const u8 key[32], const u8 nonce[12], const u8 *aad, int alen, const u8 *ct, int clen, u8 tag[16]) {
    u8 block[64];
    chacha_block(key, 0, nonce, block);
    Poly p;
    poly_init(&p, block);
    static const u8 zeros[16];
    poly_update(&p, aad, alen);
    if (alen % 16) poly_update(&p, zeros, 16 - alen % 16);
    poly_update(&p, ct, clen);
    if (clen % 16) poly_update(&p, zeros, 16 - clen % 16);
    u8 lens[16];
    for (int i = 0; i < 8; i++) {
        lens[i] = (u8)((u64)alen >> (8 * i));
        lens[8 + i] = (u8)((u64)clen >> (8 * i));
    }
    poly_update(&p, lens, 16);
    poly_final(&p, tag);
}

// ================================================================ TLS 1.3

struct Tls {
    int sock;
    u8 ckey[32], civ[12], skey[32], siv[12];
    u64 cseq, sseq;
    u8 *rec;                    // one decrypted record
    int rec_len, rec_pos;
    u8 inner_type;
    bool eof;
    u8 *hs;                     // transcript of handshake messages
    int hs_len, hs_cap;
};

static void hs_add(Tls *t, const u8 *m, int n) {
    if (t->hs_len + n > t->hs_cap) {
        int nc = MAX(t->hs_cap * 2, t->hs_len + n + 4096);
        u8 *b = kmalloc(nc);
        if (t->hs) memcpy(b, t->hs, t->hs_len);
        kfree(t->hs);
        t->hs = b;
        t->hs_cap = nc;
    }
    memcpy(t->hs + t->hs_len, m, n);
    t->hs_len += n;
}

static void transcript(Tls *t, u8 out[32]) { sha256(t->hs, t->hs_len, out); }

static bool read_exact(Tls *t, u8 *buf, int n) {
    int got = 0;
    while (got < n) {
        int r = tcp_recv(t->sock, buf + got, n - got, 15000);
        if (r <= 0) return false;
        got += r;
    }
    return true;
}

static void make_nonce(const u8 iv[12], u64 seq, u8 out[12]) {
    memcpy(out, iv, 12);
    for (int i = 0; i < 8; i++) out[11 - i] ^= (u8)(seq >> (8 * i));
}

// reads one record; decrypts it when keys are set. Returns content type or -1.
static int read_record(Tls *t, bool encrypted) {
    u8 hdr[5];
    if (!read_exact(t, hdr, 5)) return -1;
    int type = hdr[0], len = (hdr[3] << 8) | hdr[4];
    if (len > 16384 + 256) return -1;
    if (!read_exact(t, t->rec, len)) return -1;
    t->rec_len = len;
    t->rec_pos = 0;
    if (type != 23 || !encrypted) return type;
    if (len < 17) return -1;
    u8 nonce[12], tag[16];
    make_nonce(t->siv, t->sseq++, nonce);
    aead_tag(t->skey, nonce, hdr, 5, t->rec, len - 16, tag);
    u8 diff = 0;
    for (int i = 0; i < 16; i++) diff |= tag[i] ^ t->rec[len - 16 + i];
    if (diff) {
        klog("tls: record failed authentication");
        return -1;
    }
    chacha_xor(t->skey, 1, nonce, t->rec, len - 16);
    int n = len - 16;
    while (n > 0 && t->rec[n - 1] == 0) n--;
    if (n == 0) return -1;
    t->inner_type = t->rec[n - 1];
    t->rec_len = n - 1;
    return 23;
}

static bool write_record(Tls *t, u8 inner, const u8 *data, int len) {
    u8 *buf = kmalloc(len + 5 + 1 + 16);
    buf[0] = 23;
    buf[1] = 3;
    buf[2] = 3;
    int clen = len + 1 + 16;
    buf[3] = (u8)(clen >> 8);
    buf[4] = (u8)clen;
    memcpy(buf + 5, data, len);
    buf[5 + len] = inner;
    u8 nonce[12];
    make_nonce(t->civ, t->cseq++, nonce);
    chacha_xor(t->ckey, 1, nonce, buf + 5, len + 1);
    aead_tag(t->ckey, nonce, buf, 5, buf + 5, len + 1, buf + 5 + len + 1);
    bool ok = tcp_send(t->sock, buf, 5 + clen) == 5 + clen;
    kfree(buf);
    return ok;
}

static void put16(u8 *p, int v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }

static int client_hello(u8 *b, const char *host, const u8 pub[32]) {
    int o = 4;
    b[o++] = 3; b[o++] = 3;
    for (int i = 0; i < 32; i++) b[o++] = (u8)k_rand();
    b[o++] = 32;
    for (int i = 0; i < 32; i++) b[o++] = (u8)k_rand();
    put16(b + o, 2); o += 2;
    put16(b + o, 0x1303); o += 2;           // TLS_CHACHA20_POLY1305_SHA256
    b[o++] = 1; b[o++] = 0;
    int ext_at = o;
    o += 2;
    int hl = (int)strlen(host);
    // server_name
    put16(b + o, 0); put16(b + o + 2, hl + 5); put16(b + o + 4, hl + 3); b[o + 6] = 0; put16(b + o + 7, hl);
    memcpy(b + o + 9, host, hl);
    o += 9 + hl;
    // supported_groups: x25519
    put16(b + o, 10); put16(b + o + 2, 4); put16(b + o + 4, 2); put16(b + o + 6, 0x001d); o += 8;
    // signature_algorithms
    static const u16 sigs[] = { 0x0403, 0x0804, 0x0401, 0x0503, 0x0805, 0x0501, 0x0806, 0x0601, 0x0807 };
    put16(b + o, 13); put16(b + o + 2, 2 + 2 * COUNT(sigs)); put16(b + o + 4, 2 * COUNT(sigs)); o += 6;
    for (int i = 0; i < COUNT(sigs); i++) { put16(b + o, sigs[i]); o += 2; }
    // supported_versions: TLS 1.3
    put16(b + o, 43); put16(b + o + 2, 3); b[o + 4] = 2; put16(b + o + 5, 0x0304); o += 7;
    // key_share
    put16(b + o, 51); put16(b + o + 2, 38); put16(b + o + 4, 36); put16(b + o + 6, 0x001d); put16(b + o + 8, 32);
    memcpy(b + o + 10, pub, 32);
    o += 42;
    // ALPN: http/1.1
    put16(b + o, 16); put16(b + o + 2, 11); put16(b + o + 4, 9); b[o + 6] = 8; memcpy(b + o + 7, "http/1.1", 8); o += 15;
    put16(b + ext_at, o - ext_at - 2);
    b[0] = 1;
    b[1] = 0;
    put16(b + 2, o - 4);
    return o;
}

static void set_keys(const u8 secret[32], u8 key[32], u8 iv[12]) {
    expand_label(secret, "key", NULL, 0, key, 32);
    expand_label(secret, "iv", NULL, 0, iv, 12);
}

#define FAIL(...) do { snprintf(err, errcap, __VA_ARGS__); klog("tls: %s", err); goto fail; } while (0)

Tls *tls_connect(int sock, const char *host, char *err, int errcap) {
    Tls *t = kcalloc(sizeof *t);
    t->sock = sock;
    t->rec = kmalloc(16384 + 512);
    u8 priv[32], pub[32], base[32] = { 9 };
    for (int i = 0; i < 32; i++) priv[i] = (u8)k_rand();
    x25519(pub, priv, base);
    // ClientHello
    u8 ch[512];
    int chn = client_hello(ch, host, pub);
    u8 rec[5] = { 22, 3, 1, (u8)(chn >> 8), (u8)chn };
    if (tcp_send(sock, rec, 5) != 5 || tcp_send(sock, ch, chn) != chn) FAIL("could not send hello");
    hs_add(t, ch, chn);
    // ServerHello (plaintext handshake record)
    int type;
    do type = read_record(t, false); while (type == 20);
    if (type == 21) FAIL("the server refused the connection (alert %d)", t->rec_len > 1 ? t->rec[1] : 0);
    if (type != 22 || t->rec_len < 4 || t->rec[0] != 2) FAIL("unexpected answer from the server");
    int shlen = (t->rec[1] << 16) | (t->rec[2] << 8) | t->rec[3];
    if (shlen + 4 > t->rec_len) FAIL("ServerHello split over records");
    u8 *sh = t->rec + 4;
    static const u8 hrr[32] = { 0xCF, 0x21, 0xAD, 0x74, 0xE5, 0x9A, 0x61, 0x11, 0xBE, 0x1D, 0x8C, 0x02, 0x1E, 0x65, 0xB8, 0x91,
                                0xC2, 0xA2, 0x11, 0x16, 0x7A, 0xBB, 0x8C, 0x5E, 0x07, 0x9E, 0x09, 0xE2, 0xC8, 0xA8, 0x33, 0x9C };
    if (!memcmp(sh + 2, hrr, 32)) FAIL("server wants a different key exchange");
    int o = 2 + 32;
    o += 1 + sh[o];
    int suite = (sh[o] << 8) | sh[o + 1];
    o += 3;
    if (suite != 0x1303) FAIL("server chose cipher %04x", suite);
    int elen = (sh[o] << 8) | sh[o + 1];
    o += 2;
    int eend = o + elen;
    u8 spub[32];
    bool have_key = false, v13 = false;
    while (o + 4 <= eend) {
        int et = (sh[o] << 8) | sh[o + 1], el = (sh[o + 2] << 8) | sh[o + 3];
        const u8 *ed = sh + o + 4;
        if (et == 43 && el >= 2 && ((ed[0] << 8) | ed[1]) == 0x0304) v13 = true;
        if (et == 51 && el >= 36 && ((ed[0] << 8) | ed[1]) == 0x001d && ((ed[2] << 8) | ed[3]) == 32) {
            memcpy(spub, ed + 4, 32);
            have_key = true;
        }
        o += 4 + el;
    }
    if (!v13) FAIL("server does not speak TLS 1.3");
    if (!have_key) FAIL("no key share from the server");
    hs_add(t, t->rec, shlen + 4);
    // handshake keys
    u8 shared[32], zeros[32] = { 0 }, early[32], derived[32], hsec[32], empty_hash[32], th[32];
    u8 c_hs[32], s_hs[32];
    x25519(shared, priv, spub);
    hkdf_extract(zeros, 32, zeros, 32, early);
    sha256("", 0, empty_hash);
    expand_label(early, "derived", empty_hash, 32, derived, 32);
    hkdf_extract(derived, 32, shared, 32, hsec);
    transcript(t, th);
    expand_label(hsec, "c hs traffic", th, 32, c_hs, 32);
    expand_label(hsec, "s hs traffic", th, 32, s_hs, 32);
    set_keys(c_hs, t->ckey, t->civ);
    set_keys(s_hs, t->skey, t->siv);
    // encrypted handshake: EncryptedExtensions, Certificate, CertificateVerify, Finished
    u8 *msgs = kmalloc(65536);
    int mlen = 0;
    bool finished = false;
    while (!finished) {
        type = read_record(t, true);
        if (type == 20) continue;
        if (type != 23) FAIL("handshake broke off");
        if (t->inner_type == 21) FAIL("server alert %d", t->rec_len > 1 ? t->rec[1] : 0);
        if (t->inner_type != 22) continue;
        if (mlen + t->rec_len > 65536) FAIL("handshake too large");
        memcpy(msgs + mlen, t->rec, t->rec_len);
        mlen += t->rec_len;
        int p = 0;
        while (p + 4 <= mlen) {
            int mt = msgs[p], ml = (msgs[p + 1] << 16) | (msgs[p + 2] << 8) | msgs[p + 3];
            if (p + 4 + ml > mlen) break;
            if (mt == 20) {
                u8 fkey[32], expect[32];
                transcript(t, th);
                expand_label(s_hs, "finished", NULL, 0, fkey, 32);
                hmac(fkey, 32, th, 32, expect);
                if (ml != 32 || memcmp(expect, msgs + p + 4, 32)) FAIL("server Finished does not match");
                finished = true;
            }
            hs_add(t, msgs + p, 4 + ml);
            p += 4 + ml;
            if (finished) break;
        }
        memmove(msgs, msgs + p, mlen - p);
        mlen -= p;
    }
    kfree(msgs);
    // application secrets from the transcript through server Finished
    u8 msec[32], c_ap[32], s_ap[32];
    transcript(t, th);
    expand_label(hsec, "derived", empty_hash, 32, derived, 32);
    hkdf_extract(derived, 32, zeros, 32, msec);
    expand_label(msec, "c ap traffic", th, 32, c_ap, 32);
    expand_label(msec, "s ap traffic", th, 32, s_ap, 32);
    // client Finished
    static const u8 ccs[6] = { 20, 3, 3, 0, 1, 1 };
    tcp_send(sock, ccs, 6);
    u8 fkey[32], fin[36];
    expand_label(c_hs, "finished", NULL, 0, fkey, 32);
    fin[0] = 20;
    fin[1] = 0;
    fin[2] = 0;
    fin[3] = 32;
    hmac(fkey, 32, th, 32, fin + 4);
    if (!write_record(t, 22, fin, 36)) FAIL("could not send Finished");
    set_keys(c_ap, t->ckey, t->civ);
    set_keys(s_ap, t->skey, t->siv);
    t->cseq = t->sseq = 0;
    t->rec_len = t->rec_pos = 0;
    kfree(t->hs);
    t->hs = NULL;
    return t;
fail:
    kfree(t->hs);
    kfree(t->rec);
    kfree(t);
    return NULL;
}

int tls_send(Tls *t, const void *data, int len) {
    const u8 *d = data;
    int done = 0;
    while (done < len) {
        int n = MIN(16000, len - done);
        if (!write_record(t, 23, d + done, n)) return -1;
        done += n;
    }
    return done;
}

int tls_recv(Tls *t, void *buf, int cap, int timeout_ms) {
    (void)timeout_ms;
    for (;;) {
        if (t->rec_pos < t->rec_len && t->inner_type == 23) {
            int n = MIN(cap, t->rec_len - t->rec_pos);
            memcpy(buf, t->rec + t->rec_pos, n);
            t->rec_pos += n;
            return n;
        }
        if (t->eof) return 0;
        int type = read_record(t, true);
        if (type < 0) {
            t->eof = true;
            return 0;
        }
        if (type != 23) continue;
        if (t->inner_type == 21) {
            t->eof = true;
            return 0;
        }
        if (t->inner_type != 23) t->rec_len = 0;   // session tickets and such
    }
}

void tls_close(Tls *t) {
    if (!t) return;
    kfree(t->rec);
    kfree(t->hs);
    kfree(t);
}
