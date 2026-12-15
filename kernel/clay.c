// clay.c - the Clay compiler. Clay is a C dialect in the spirit of HolyC: the
// shell speaks it, and source is compiled straight to x86-64 machine code in
// memory, then run. One pass: a recursive-descent parser that emits code as
// it goes, keeping values in rax and spilling to the stack.
//
// Calling convention between Clay functions: every argument is an 8-byte
// value pushed left to right, the caller pops them, the result is in rax
// (floats as their bit pattern). Built-ins get (i64 *args, int n) instead.
#include "clay.h"

// ================================================================ types

static Type T_void  = { TY_VOID, 0, 1, false, true };
static Type T_i8    = { TY_INT, 1, 1, false, true };
static Type T_u8    = { TY_INT, 1, 1, true, true };
static Type T_i16   = { TY_INT, 2, 2, false, true };
static Type T_u16   = { TY_INT, 2, 2, true, true };
static Type T_i32   = { TY_INT, 4, 4, false, true };
static Type T_u32   = { TY_INT, 4, 4, true, true };
static Type T_int   = { TY_INT, 8, 8, false, true };
static Type T_u64   = { TY_INT, 8, 8, true, true };
static Type T_float = { TY_FLOAT, 8, 8, false, true };
static Type T_bool  = { TY_INT, 1, 1, true, true };
static Type T_auto  = { TY_VOID, 0, 1, false, true };
static Type T_string = { .kind = TY_PTR, .size = 8, .align = 8, .uns = true, .is_static = true, .base = &T_u8, .is_str = true };

typedef struct FuncInfo {
    char name[48];
    Type *ret;
    int np;
    Type *pt[16];
    bool hasdef[16];
    i64 defv[16];
    u64 *slot;
    bool defined;
    bool is_ref[16];
    bool variadic;
    int code_len;            // bytes of machine code (for Uf)
} FuncInfo;

enum { S_GLOBAL = 1, S_CONST, S_FUNC, S_TYPE, S_LOCAL };

typedef struct Sym {
    struct Sym *next;
    char name[48];
    int kind;
    Type *type;
    i64 val;             // address, constant bits, or rbp offset
    FuncInfo *fn;
    bool ref;            // a C++ reference: the slot holds a pointer
    bool is_static;      // a C static local: val is an address
} Sym;

struct ClayCtx {
    Sym *hash[256];
    void **allocs;
    int nalloc, capalloc;
    i64 last_value;
    Type *last_type;
    bool no_run;
    int depth;
    int anon;
};

extern void clay_undef_stub(void);

static void *ctx_alloc(ClayCtx *c, usize n) {
    void *p = kcalloc(n);
    if (!p) task_raise("out of memory");
    if (c->nalloc == c->capalloc) {
        int nc = c->capalloc ? c->capalloc * 2 : 64;
        void **na = kmalloc(sizeof(void *) * nc);
        if (!na) task_raise("out of memory");
        if (c->allocs) memcpy(na, c->allocs, sizeof(void *) * c->nalloc);
        kfree(c->allocs);
        c->allocs = na;
        c->capalloc = nc;
    }
    c->allocs[c->nalloc++] = p;
    return p;
}

ClayCtx *clay_new(void) {
    return kcalloc(sizeof(ClayCtx));
}

void clay_free(ClayCtx *c) {
    if (!c) return;
    for (int i = 0; i < c->nalloc; i++) kfree(c->allocs[i]);
    kfree(c->allocs);
    kfree(c);
}

static u32 hash_name(const char *s, int len) {
    u32 h = 2166136261u;
    for (int i = 0; i < len; i++) h = (h ^ (u8)s[i]) * 16777619u;
    return h;
}

static Sym *ctx_find(ClayCtx *c, const char *s, int len) {
    for (Sym *y = c->hash[hash_name(s, len) & 255]; y; y = y->next)
        if ((int)strlen(y->name) == len && !strncmp(y->name, s, len)) return y;
    return NULL;
}

static Sym *ctx_add(ClayCtx *c, const char *s, int len, int kind) {
    Sym *y = ctx_find(c, s, len);
    if (!y) {
        y = ctx_alloc(c, sizeof *y);
        memcpy(y->name, s, MIN(len, 47));
        u32 h = hash_name(s, len) & 255;
        y->next = c->hash[h];
        c->hash[h] = y;
    }
    y->kind = kind;
    return y;
}

// built-in function / constant lookup
static i16 bi_hash[1024], bc_hash[512];

void clay_init(void) {
    for (int i = 0; i < clay_nbuiltins; i++) {
        const char *n = clay_builtins[i].name;
        u32 h = hash_name(n, (int)strlen(n)) & 1023;
        while (bi_hash[h]) h = (h + 1) & 1023;
        bi_hash[h] = (i16)(i + 1);
    }
    for (int i = 0; i < clay_nconsts; i++) {
        const char *n = clay_consts[i].name;
        u32 h = hash_name(n, (int)strlen(n)) & 511;
        while (bc_hash[h]) h = (h + 1) & 511;
        bc_hash[h] = (i16)(i + 1);
    }
    clay_lib_init();
}

static const Builtin *find_builtin(const char *s, int len) {
    u32 h = hash_name(s, len) & 1023;
    while (bi_hash[h]) {
        const Builtin *b = &clay_builtins[bi_hash[h] - 1];
        if ((int)strlen(b->name) == len && !strncmp(b->name, s, len)) return b;
        h = (h + 1) & 1023;
    }
    return NULL;
}

static const BiConst *find_const(const char *s, int len) {
    u32 h = hash_name(s, len) & 511;
    while (bc_hash[h]) {
        const BiConst *b = &clay_consts[bc_hash[h] - 1];
        if ((int)strlen(b->name) == len && !strncmp(b->name, s, len)) return b;
        h = (h + 1) & 511;
    }
    return NULL;
}

static const char *type_words[] = {
    "int", "i64", "i32", "i16", "i8", "u64", "u32", "u16", "u8", "char", "bool", "float",
    "f64", "double", "void", "long", "short", "str", "struct", "class", "enum", "const",
    "static", "byte", "unsigned", "signed", "volatile", "register", "inline", "extern",
    "restrict", "_Bool", "union", "auto", "string", "virtual", "explicit", "constexpr", "mutable", NULL,
};
static const char *keywords[] = {
    "if", "else", "while", "for", "do", "break", "continue", "return", "switch", "case",
    "default", "sizeof", "true", "false", "NULL", "null", "include", "define", "typedef",
    "new", "delete", "this", "nullptr", "public", "private", "protected", "namespace",
    "using", "asm", "template", "cout", "cin", "endl", "cerr", NULL,
};

// 1 keyword, 2 type word, 3 built-in function, 4 constant (used by the editor)
int clay_builtin_kind(const char *s, int len) {
    for (int i = 0; keywords[i]; i++)
        if ((int)strlen(keywords[i]) == len && !strncmp(keywords[i], s, len)) return 1;
    for (int i = 0; type_words[i]; i++)
        if ((int)strlen(type_words[i]) == len && !strncmp(type_words[i], s, len)) return 2;
    if (find_builtin(s, len)) return 3;
    if (find_const(s, len)) return 4;
    return 0;
}

const char *clay_builtin_name(int i) {
    if (i < 0 || i >= clay_nbuiltins) return NULL;
    return clay_builtins[i].name[0] == '_' ? "" : clay_builtins[i].name;
}

bool clay_is_known(ClayCtx *c, const char *name) {
    int len = (int)strlen(name);
    return (c && ctx_find(c, name, len)) || find_builtin(name, len) || find_const(name, len);
}

// ================================================================ lexer

enum { TK_EOF, TK_ID, TK_INT, TK_FLOAT, TK_STR, TK_OP };

#define OP2(a, b) (((a) << 8) | (b))
#define OP3(a, b, c) (((a) << 16) | ((b) << 8) | (c))

typedef struct {
    int kind;
    const char *s;
    int len;
    i64 ival;
    double fval;
    char *str;
    int slen;
    int line, col;
    int op;
} Token;

typedef struct Loop {
    int *brk, nbrk, capbrk;
    int *cont, ncont, capcont;
    bool is_switch;
    struct Loop *up;
} Loop;

typedef struct {
    Sym sym;
    int scope;
} Local;

typedef struct {
    u8 *buf;
    int len, cap;
} Emit;

typedef struct {
    ClayCtx *ctx;
    Token *tk;
    int ntk, p;
    const char *file;
    const char *src;
    char *err;
    usize errcap;
    u64 jb[10];
    Emit *e;
    // the function being compiled
    Local *locals;
    int nlocals, caplocals;
    int scope;
    int frame;
    Type *ret_type;
    bool in_func;
    Loop *loop;
    // results
    bool last_expr;          // last top-level statement was a plain expression
    Type *last_type;
    // temporaries freed at the end
    void **tmp;
    int ntmp, captmp;
    // C / C++
    int lang;
    struct Macro *macros;
    Type *cur_class;         // the class whose method is being compiled
    bool saw_static, saw_extern;
} P;

static void tmp_track(P *p, void *ptr) {
    if (p->ntmp == p->captmp) {
        int nc = p->captmp ? p->captmp * 2 : 32;
        void **n = kmalloc(sizeof(void *) * nc);
        if (p->tmp) memcpy(n, p->tmp, sizeof(void *) * p->ntmp);
        kfree(p->tmp);
        p->tmp = n;
        p->captmp = nc;
    }
    p->tmp[p->ntmp++] = ptr;
}

static void *tmp_alloc(P *p, usize n) {
    void *ptr = kcalloc(n);
    if (!ptr) task_raise("out of memory");
    tmp_track(p, ptr);
    return ptr;
}

static void tmp_free_all(P *p) {
    for (int i = 0; i < p->ntmp; i++) kfree(p->tmp[i]);
    kfree(p->tmp);
    p->tmp = NULL;
    p->ntmp = p->captmp = 0;
}

static void error_at(P *p, Token *t, const char *fmt, ...) __attribute__((noreturn));
static void error_at(P *p, Token *t, const char *fmt, ...) {
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    if (t) snprintf(p->err, p->errcap, "%s:%d:%d: %s", p->file, t->line, t->col, msg);
    else snprintf(p->err, p->errcap, "%s: %s", p->file, msg);
    k_longjmp(p->jb, 1);
}

#define ERR(...) error_at(p, &p->tk[p->p], __VA_ARGS__)

static int esc_char(const char **sp) {
    const char *s = *sp;
    int c = *s++;
    if (c != '\\') { *sp = s; return c; }
    c = *s++;
    switch (c) {
    case 'n': c = '\n'; break;
    case 't': c = '\t'; break;
    case 'r': c = '\r'; break;
    case '0': c = 0; break;
    case 'e': c = 27; break;
    case 'a': c = 7; break;
    case 'b': c = 8; break;
    case 'x': {
        int v = 0, k = 0;
        while (k < 2 && isxdigit(*s)) {
            v = v * 16 + (isdigit(*s) ? *s - '0' : (tolower(*s) - 'a' + 10));
            s++;
            k++;
        }
        c = v;
        break;
    }
    default: break;   // \\ \' \" and anything else: the char itself
    }
    *sp = s;
    return c;
}

static const int ops3[] = { OP3('<', '<', '='), OP3('>', '>', '='), OP3('.', '.', '.'), 0 };
static const int ops2[] = {
    OP2('+', '='), OP2('-', '='), OP2('*', '='), OP2('/', '='), OP2('%', '='), OP2('&', '='),
    OP2('|', '='), OP2('^', '='), OP2('=', '='), OP2('!', '='), OP2('<', '='), OP2('>', '='),
    OP2('&', '&'), OP2('|', '|'), OP2('+', '+'), OP2('-', '-'), OP2('<', '<'), OP2('>', '>'),
    OP2('-', '>'), OP2(':', ':'), 0,
};

static void lex(P *p, const char *src) {
    int cap = 256, n = 0;
    Token *tk = kmalloc(sizeof(Token) * cap);
    int line = 1;
    const char *ls = src, *s = src;
    for (;;) {
        // whitespace and comments
        for (;;) {
            if (*s == '\n') { line++; s++; ls = s; }
            else if (isspace(*s)) s++;
            else if (s[0] == '/' && s[1] == '/') { while (*s && *s != '\n') s++; }
            else if (s[0] == '/' && s[1] == '*') {
                s += 2;
                while (*s && !(s[0] == '*' && s[1] == '/')) {
                    if (*s == '\n') { line++; ls = s + 1; }
                    s++;
                }
                if (*s) s += 2;
            } else break;
        }
        if (n + 1 >= cap) {
            cap *= 2;
            Token *nt = kmalloc(sizeof(Token) * cap);
            memcpy(nt, tk, sizeof(Token) * n);
            kfree(tk);
            tk = nt;
        }
        Token *t = &tk[n];
        memset(t, 0, sizeof *t);
        t->s = s;
        t->line = line;
        t->col = (int)(s - ls) + 1;
        if (!*s) {
            t->kind = TK_EOF;
            n++;
            break;
        }
        if (isalpha(*s) || *s == '_') {
            while (isalnum(*s) || *s == '_') s++;
            t->kind = TK_ID;
        } else if (isdigit(*s) || (*s == '.' && isdigit(s[1]))) {
            const char *st = s;
            bool isf = false;
            if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X' || s[1] == 'b' || s[1] == 'B')) {
                t->ival = strtoll(s, &s, 0);
            } else {
                const char *q = s;
                while (isdigit(*q)) q++;
                if (*q == '.' || *q == 'e' || *q == 'E') isf = true;
                if (isf) t->fval = strtod(s, &s);
                else t->ival = strtoll(s, &s, 10);
                if (isf && s == st) s++;
            }
            t->kind = isf ? TK_FLOAT : TK_INT;
            while (*s == 'u' || *s == 'U' || *s == 'l' || *s == 'L' || (isf && (*s == 'f' || *s == 'F'))) s++;
            if (isalpha(*s) || *s == '_') {
                p->tk = tk;
                p->ntk = n + 1;
                t->len = (int)(s - t->s) + 1;
                error_at(p, t, "bad number");
            }
        } else if (*s == '"') {
            s++;
            const char *st = s;
            int cnt = 0;
            while (*s && *s != '"' && *s != '\n') {
                esc_char(&s);
                cnt++;
            }
            if (*s != '"') {
                p->tk = tk;
                p->ntk = n + 1;
                error_at(p, t, "unterminated string");
            }
            char *str = kmalloc(cnt + 1);
            tmp_track(p, str);
            const char *q = st;
            for (int i = 0; i < cnt; i++) str[i] = (char)esc_char(&q);
            str[cnt] = 0;
            s++;
            t->kind = TK_STR;
            t->str = str;
            t->slen = cnt;
        } else if (*s == '\'') {
            s++;
            i64 v = 0;
            int k = 0;
            while (*s && *s != '\'' && *s != '\n' && k < 8) {
                v |= (i64)(u8)esc_char(&s) << (8 * k);
                k++;
            }
            if (*s != '\'') {
                p->tk = tk;
                p->ntk = n + 1;
                error_at(p, t, "unterminated character");
            }
            s++;
            t->kind = TK_INT;
            t->ival = v;
        } else {
            t->kind = TK_OP;
            int o3 = s[0] && s[1] ? OP3((u8)s[0], (u8)s[1], (u8)s[2]) : 0;
            int o2 = s[0] ? OP2((u8)s[0], (u8)s[1]) : 0;
            t->op = (u8)s[0];
            int adv = 1;
            for (int i = 0; ops3[i]; i++) if (ops3[i] == o3) { t->op = o3; adv = 3; }
            if (adv == 1) for (int i = 0; ops2[i]; i++) if (ops2[i] == o2) { t->op = o2; adv = 2; }
            s += adv;
        }
        t->len = (int)(s - t->s);
        n++;
    }
    p->tk = tk;
    p->ntk = n;
    tmp_track(p, tk);
}

static Token *lex_file(P *p, const char *src, int *n) {
    Token *save = p->tk;
    int sn = p->ntk;
    lex(p, src);
    Token *r = p->tk;
    *n = p->ntk;
    p->tk = save;
    p->ntk = sn;
    return r;
}

static Token *cur(P *p) { return &p->tk[p->p]; }
static Token *peek(P *p, int k) { int i = p->p + k; return &p->tk[i < p->ntk ? i : p->ntk - 1]; }
static bool is_op(Token *t, int op) { return t->kind == TK_OP && t->op == op; }
static bool is_id(Token *t, const char *s) { return t->kind == TK_ID && (int)strlen(s) == t->len && !strncmp(t->s, s, t->len); }
static bool accept(P *p, int op) { if (is_op(cur(p), op)) { p->p++; return true; } return false; }
static bool accept_id(P *p, const char *s) { if (is_id(cur(p), s)) { p->p++; return true; } return false; }

static void op_name(int op, char *out) {
    int k = 0;
    if (op > 0xFFFF) out[k++] = (char)(op >> 16);
    if (op > 0xFF) out[k++] = (char)(op >> 8);
    out[k++] = (char)op;
    out[k] = 0;
}

static void expect(P *p, int op) {
    if (accept(p, op)) return;
    char nm[4];
    op_name(op, nm);
    Token *t = cur(p);
    if (t->kind == TK_EOF) ERR("expected '%s' but the code ended", nm);
    ERR("expected '%s' before '%.*s'", nm, t->len, t->s);
}

static void name_of(Token *t, char *out, int cap) {
    int n = MIN(t->len, cap - 1);
    memcpy(out, t->s, n);
    out[n] = 0;
}

// ================================================================ emitter

static void eb(P *p, u8 b) {
    Emit *e = p->e;
    if (e->len == e->cap) {
        int nc = e->cap ? e->cap * 2 : 1024;
        u8 *nb = kmalloc(nc);
        if (!nb) task_raise("out of memory");
        if (e->buf) memcpy(nb, e->buf, e->len);
        kfree(e->buf);
        e->buf = nb;
        e->cap = nc;
    }
    e->buf[e->len++] = b;
}

static void ebs(P *p, const char *bytes, int n) { for (int i = 0; i < n; i++) eb(p, (u8)bytes[i]); }
#define EMIT(...) do { static const char _b[] = { __VA_ARGS__ }; ebs(p, _b, sizeof _b); } while (0)
static void e32(P *p, u32 v) { for (int i = 0; i < 4; i++) eb(p, (u8)(v >> (8 * i))); }
static void e64(P *p, u64 v) { for (int i = 0; i < 8; i++) eb(p, (u8)(v >> (8 * i))); }
static int here(P *p) { return p->e->len; }
static void patch32(P *p, int at, u32 v) { for (int i = 0; i < 4; i++) p->e->buf[at + i] = (u8)(v >> (8 * i)); }

static void mov_rax(P *p, i64 v) {
    if (v == 0) EMIT(0x31, 0xC0);
    else if (v >= -2147483648LL && v <= 2147483647LL) { EMIT(0x48, 0xC7, 0xC0); e32(p, (u32)v); }
    else if (v > 0 && v <= 0xFFFFFFFFLL) { eb(p, 0xB8); e32(p, (u32)v); }
    else { EMIT(0x48, 0xB8); e64(p, (u64)v); }
}

static void mov_rax64(P *p, u64 v) { EMIT(0x48, 0xB8); e64(p, v); }
static void push_rax(P *p) { eb(p, 0x50); }
static void pop_rax(P *p) { eb(p, 0x58); }
static void pop_rcx(P *p) { eb(p, 0x59); }
static void xchg(P *p) { EMIT(0x48, 0x91); }

// jumps: return the position of the rel32 to patch
static int jmp_fwd(P *p) { eb(p, 0xE9); int at = here(p); e32(p, 0); return at; }
static int jz_fwd(P *p) { EMIT(0x0F, 0x84); int at = here(p); e32(p, 0); return at; }
static int jnz_fwd(P *p) { EMIT(0x0F, 0x85); int at = here(p); e32(p, 0); return at; }
static void patch_here(P *p, int at) { patch32(p, at, (u32)(here(p) - (at + 4))); }
static void patch_to(P *p, int at, int target) { patch32(p, at, (u32)(target - (at + 4))); }
static void jmp_back(P *p, int target) { eb(p, 0xE9); e32(p, (u32)(target - (here(p) + 4))); }

static void test_rax(P *p) { EMIT(0x48, 0x85, 0xC0); }

static void emit_tick(P *p) {
    mov_rax64(p, (u64)&g_resched);
    EMIT(0x80, 0x38, 0x00);              // cmp byte [rax], 0
    EMIT(0x74, 12);                      // je +12
    mov_rax64(p, (u64)clay_tick_stub);
    EMIT(0xFF, 0xD0);                    // call rax
}

static void load(P *p, Type *t) {
    switch (t->kind) {
    case TY_INT: case TY_PTR: case TY_FLOAT:
        switch (t->size) {
        case 1: if (t->uns) EMIT(0x0F, 0xB6, 0x00); else EMIT(0x48, 0x0F, 0xBE, 0x00); break;
        case 2: if (t->uns) EMIT(0x0F, 0xB7, 0x00); else EMIT(0x48, 0x0F, 0xBF, 0x00); break;
        case 4: if (t->uns) EMIT(0x8B, 0x00); else EMIT(0x48, 0x63, 0x00); break;
        default: EMIT(0x48, 0x8B, 0x00); break;
        }
        break;
    default:
        break;   // arrays and structs: the address is the value
    }
}

// [rcx] = rax
static void store(P *p, Type *t) {
    if (t->kind == TY_STRUCT) {
        EMIT(0x48, 0x89, 0xC6);          // mov rsi, rax
        EMIT(0x48, 0x89, 0xCF);          // mov rdi, rcx
        eb(p, 0x57);                     // push rdi
        eb(p, 0xB9); e32(p, (u32)t->size);
        EMIT(0xF3, 0xA4);                // rep movsb
        pop_rax(p);
        return;
    }
    switch (t->size) {
    case 1: EMIT(0x88, 0x01); break;
    case 2: EMIT(0x66, 0x89, 0x01); break;
    case 4: EMIT(0x89, 0x01); break;
    default: EMIT(0x48, 0x89, 0x01); break;
    }
}

static void int_to_float(P *p) { EMIT(0xF2, 0x48, 0x0F, 0x2A, 0xC0, 0x66, 0x48, 0x0F, 0x7E, 0xC0); }
static void float_to_int(P *p) { EMIT(0x66, 0x48, 0x0F, 0x6E, 0xC0, 0xF2, 0x48, 0x0F, 0x2C, 0xC0); }

// ================================================================ types

static Type *ptr_to(P *p, Type *t) {
    if (t->ptr_cache) return t->ptr_cache;
    Type *r = t->is_static ? kcalloc_sys(sizeof *r) : ctx_alloc(p->ctx, sizeof *r);
    r->kind = TY_PTR;
    r->size = 8;
    r->align = 8;
    r->uns = true;
    r->base = t;
    r->is_static = t->is_static;
    t->ptr_cache = r;
    return r;
}

static Type *array_of(P *p, Type *t, int len) {
    Type *r = ctx_alloc(p->ctx, sizeof *r);
    r->kind = TY_ARRAY;
    r->base = t;
    r->len = len;
    r->size = len < 0 ? 0 : t->size * len;
    r->align = t->align;
    return r;
}

static bool is_num(Type *t) { return t->kind == TY_INT || t->kind == TY_FLOAT; }
static bool is_ptrish(Type *t) { return t->kind == TY_PTR || t->kind == TY_ARRAY; }
static bool is_scalar(Type *t) { return t->kind == TY_INT || t->kind == TY_FLOAT || t->kind == TY_PTR; }

static void type_str(Type *t, char *out, int cap) {
    switch (t->kind) {
    case TY_VOID: strlcpy(out, "void", cap); break;
    case TY_FLOAT: strlcpy(out, "float", cap); break;
    case TY_INT:
        if (t->size == 8 && !t->uns) strlcpy(out, "int", cap);
        else snprintf(out, cap, "%c%d", t->uns ? 'u' : 'i', t->size * 8);
        break;
    case TY_PTR: {
        char b[64];
        type_str(t->base, b, sizeof b);
        snprintf(out, cap, "%s*", b);
        break;
    }
    case TY_ARRAY: {
        char b[64];
        type_str(t->base, b, sizeof b);
        snprintf(out, cap, "%s[%d]", b, t->len);
        break;
    }
    case TY_STRUCT: strlcpy(out, t->st->name, cap); break;
    }
}

// rax holds a value of type from; make it a value of type to
static void convert(P *p, Type *from, Type *to, Token *at) {
    if (to->kind == TY_VOID) return;
    if (to->kind == TY_FLOAT && from->kind == TY_INT) { int_to_float(p); return; }
    if (to->kind == TY_INT && from->kind == TY_FLOAT) { float_to_int(p); return; }
    if (to->kind == from->kind && to->kind != TY_STRUCT) return;
    if ((to->kind == TY_PTR || to->kind == TY_INT) && (is_ptrish(from) || from->kind == TY_INT)) return;
    if (to->kind == TY_STRUCT && from->kind == TY_STRUCT && to->st == from->st) return;
    char a[64], b[64];
    type_str(from, a, sizeof a);
    type_str(to, b, sizeof b);
    error_at(p, at, "cannot use a %s as a %s", a, b);
}

// ================================================================ symbols

static Local *find_local(P *p, const char *s, int len) {
    for (int i = p->nlocals - 1; i >= 0; i--) {
        Sym *y = &p->locals[i].sym;
        if ((int)strlen(y->name) == len && !strncmp(y->name, s, len)) return &p->locals[i];
    }
    return NULL;
}

static Sym *add_local(P *p, Token *name, Type *t, int off) {
    for (int i = p->nlocals - 1; i >= 0 && p->locals[i].scope == p->scope; i--) {
        Sym *y = &p->locals[i].sym;
        if ((int)strlen(y->name) == name->len && !strncmp(y->name, name->s, name->len))
            error_at(p, name, "'%.*s' is already declared here", name->len, name->s);
    }
    if (p->nlocals == p->caplocals) {
        int nc = p->caplocals ? p->caplocals * 2 : 32;
        Local *nl = tmp_alloc(p, sizeof(Local) * nc);
        if (p->locals) memcpy(nl, p->locals, sizeof(Local) * p->nlocals);
        p->locals = nl;
        p->caplocals = nc;
    }
    Local *l = &p->locals[p->nlocals++];
    memset(l, 0, sizeof *l);
    name_of(name, l->sym.name, sizeof l->sym.name);
    l->sym.kind = S_LOCAL;
    l->sym.type = t;
    l->sym.val = off;
    l->scope = p->scope;
    return &l->sym;
}

static int alloc_local(P *p, Type *t) {
    int al = MAX(t->align, 8);
    p->frame = (p->frame + t->size + al - 1) / al * al;
    if (p->frame > 4 * 1024 * 1024) ERR("local variables are too big (use MAlloc)");
    return -p->frame;
}

static void scope_open(P *p) { p->scope++; }
static void scope_close(P *p) {
    while (p->nlocals && p->locals[p->nlocals - 1].scope == p->scope) p->nlocals--;
    p->scope--;
}

// ================================================================ type parsing

static Type *struct_type(P *p, Token *name, bool define);

static bool is_type_start(P *p) {
    Token *t = cur(p);
    if (t->kind != TK_ID) return false;
    if ((is_id(t, "auto") || is_id(t, "string") || is_id(t, "virtual") || is_id(t, "explicit") ||
         is_id(t, "constexpr") || is_id(t, "mutable")) && p->lang != 2)
        return false;
    for (int i = 0; type_words[i]; i++)
        if ((int)strlen(type_words[i]) == t->len && !strncmp(type_words[i], t->s, t->len)) return true;
    if (find_local(p, t->s, t->len)) return false;
    Sym *y = ctx_find(p->ctx, t->s, t->len);
    return y && y->kind == S_TYPE;
}

static void parse_struct_body(P *p, Type *st);
static void parse_enum_body(P *p);

static Type *int_type(int size, bool uns) {
    switch (size) {
    case 1: return uns ? &T_u8 : &T_i8;
    case 2: return uns ? &T_u16 : &T_i16;
    case 4: return uns ? &T_u32 : &T_i32;
    default: return uns ? &T_u64 : &T_int;
    }
}

static char *ctx_string(P *p, const char *s, int n);

static Type *anon_struct(P *p, bool is_union) {
    char nm[32];
    snprintf(nm, sizeof nm, "<anon %d>", ++p->ctx->anon);
    Token fake = *cur(p);
    fake.s = ctx_string(p, nm, (int)strlen(nm));
    fake.len = (int)strlen(nm);
    Type *st = struct_type(p, &fake, true);
    st->st->is_union = is_union;
    parse_struct_body(p, st);
    return st;
}

static Type *base_type(P *p) {
    p->saw_static = p->saw_extern = false;
    // C-style specifier lists: "unsigned long long", "const char", "static int"...
    int uns = 0, longs = 0;
    bool shrt = false, any = false;
    const char *base = NULL;
    for (;;) {
        Token *q = cur(p);
        if (q->kind != TK_ID) break;
        if (is_id(q, "static")) { p->saw_static = true; p->p++; continue; }
        if (is_id(q, "extern")) { p->saw_extern = true; p->p++; continue; }
        if (is_id(q, "const") || is_id(q, "volatile") || is_id(q, "register") || is_id(q, "inline") ||
            is_id(q, "restrict") || is_id(q, "constexpr") || is_id(q, "mutable") || is_id(q, "virtual") ||
            is_id(q, "explicit")) { p->p++; continue; }
        if (is_id(q, "unsigned")) { uns = 1; any = true; p->p++; continue; }
        if (is_id(q, "signed")) { uns = 2; any = true; p->p++; continue; }
        if (is_id(q, "long")) { longs++; any = true; p->p++; continue; }
        if (is_id(q, "short")) { shrt = true; any = true; p->p++; continue; }
        if (!base && (is_id(q, "int") || is_id(q, "char") || is_id(q, "float") || is_id(q, "double") ||
                      is_id(q, "void") || is_id(q, "_Bool") || is_id(q, "bool"))) {
            static char words[7][8] = { "int", "char", "float", "double", "void", "_Bool", "bool" };
            for (int k = 0; k < 7; k++) if (is_id(q, words[k])) base = words[k];
            any = true;
            p->p++;
            continue;
        }
        break;
    }
    if (any) {
        if (base && (!strcmp(base, "float") || !strcmp(base, "double"))) return &T_float;
        if (base && !strcmp(base, "void")) return &T_void;
        if (base && (!strcmp(base, "_Bool") || !strcmp(base, "bool"))) return &T_bool;
        if (base && !strcmp(base, "char")) return uns == 1 ? &T_u8 : (uns == 2 || p->lang) ? &T_i8 : &T_u8;
        int size = shrt ? 2 : longs ? 8 : (p->lang ? 4 : 8);
        return int_type(size, uns == 1);
    }
    Token *t = cur(p);
    if (t->kind != TK_ID) ERR("expected a type");
    p->p++;
    if (p->lang == 2 && is_id(t, "auto")) return &T_auto;
    if (p->lang == 2 && is_id(t, "string")) return &T_string;
    if ((is_id(t, "struct") || is_id(t, "class") || is_id(t, "union")) && is_op(cur(p), '{'))
        return anon_struct(p, is_id(t, "union"));
    if (is_id(t, "union")) {
        Token *name = cur(p);
        if (name->kind != TK_ID) ERR("expected a union name");
        p->p++;
        Type *st = struct_type(p, name, false);
        st->st->is_union = true;
        if (is_op(cur(p), '{')) parse_struct_body(p, st);
        return st;
    }
    static const struct { const char *n; Type *t; } map[] = {
        { "int", &T_int }, { "i64", &T_int }, { "long", &T_int }, { "i32", &T_i32 },
        { "i16", &T_i16 }, { "short", &T_i16 }, { "i8", &T_i8 }, { "u64", &T_u64 },
        { "u32", &T_u32 }, { "u16", &T_u16 }, { "u8", &T_u8 }, { "char", &T_u8 },
        { "byte", &T_u8 }, { "bool", &T_u8 }, { "float", &T_float }, { "f64", &T_float },
        { "double", &T_float }, { "void", &T_void },
    };
    for (int i = 0; i < COUNT(map); i++)
        if (is_id(t, map[i].n)) return map[i].t;
    if (is_id(t, "str")) return ptr_to(p, &T_u8);
    if (is_id(t, "struct") || is_id(t, "class")) {
        Token *name = cur(p);
        if (name->kind != TK_ID) ERR("expected a struct name");
        p->p++;
        Type *st = struct_type(p, name, false);
        if (is_op(cur(p), '{')) parse_struct_body(p, st);
        return st;
    }
    if (is_id(t, "enum")) {
        if (cur(p)->kind == TK_ID) p->p++;
        if (is_op(cur(p), '{')) parse_enum_body(p);
        return &T_int;
    }
    Sym *y = ctx_find(p->ctx, t->s, t->len);
    if (y && y->kind == S_TYPE) return y->type;
    p->p--;
    ERR("unknown type '%.*s'", t->len, t->s);
}

static Type *pointers(P *p, Type *t) {
    while (accept(p, '*')) t = ptr_to(p, t);
    return t;
}

// ================================================================ constant expressions

typedef struct { bool ok, f; i64 i; double d; } CV;

static CV cx_ternary(P *p);

static CV cv_int(i64 v) { CV c = { true, false, v, 0 }; return c; }
static CV cv_bad(void) { CV c = { false, false, 0, 0 }; return c; }
static double cv_f(CV c) { return c.f ? c.d : (double)c.i; }

static CV cx_primary(P *p) {
    Token *t = cur(p);
    if (t->kind == TK_INT) { p->p++; return cv_int(t->ival); }
    if (t->kind == TK_FLOAT) { p->p++; CV c = { true, true, 0, t->fval }; return c; }
    if (is_op(t, '(')) {
        p->p++;
        if (is_type_start(p)) {
            Type *ty = pointers(p, base_type(p));
            if (!accept(p, ')')) return cv_bad();
            CV c = cx_primary(p);
            if (!c.ok) return c;
            if (ty->kind == TY_FLOAT && !c.f) { c.f = true; c.d = (double)c.i; }
            else if (ty->kind != TY_FLOAT && c.f) { c.f = false; c.i = (i64)c.d; }
            return c;
        }
        CV c = cx_ternary(p);
        if (!c.ok || !accept(p, ')')) return cv_bad();
        return c;
    }
    if (is_op(t, '-') || is_op(t, '+') || is_op(t, '~') || is_op(t, '!')) {
        p->p++;
        CV c = cx_primary(p);
        if (!c.ok) return c;
        if (t->op == '-') { if (c.f) c.d = -c.d; else c.i = -c.i; }
        else if (t->op == '~') { if (c.f) return cv_bad(); c.i = ~c.i; }
        else if (t->op == '!') { c.i = c.f ? c.d == 0 : c.i == 0; c.f = false; }
        return c;
    }
    if (is_id(t, "sizeof")) {
        p->p++;
        if (!accept(p, '(')) return cv_bad();
        if (!is_type_start(p)) return cv_bad();
        Type *ty = pointers(p, base_type(p));
        while (accept(p, '[')) {
            if (cur(p)->kind != TK_INT) return cv_bad();
            ty = array_of(p, ty, (int)cur(p)->ival);
            p->p++;
            if (!accept(p, ']')) return cv_bad();
        }
        if (!accept(p, ')')) return cv_bad();
        return cv_int(ty->size);
    }
    if (t->kind == TK_ID) {
        if (is_id(t, "true")) { p->p++; return cv_int(1); }
        if (is_id(t, "false") || is_id(t, "NULL") || is_id(t, "null")) { p->p++; return cv_int(0); }
        if (find_local(p, t->s, t->len)) return cv_bad();
        Sym *y = ctx_find(p->ctx, t->s, t->len);
        if (y) {
            if (y->kind != S_CONST) return cv_bad();
            p->p++;
            if (y->type->kind == TY_FLOAT) { CV c = { true, true, 0, bits_to_f(y->val) }; return c; }
            return cv_int(y->val);
        }
        const BiConst *bc = find_const(t->s, t->len);
        if (bc) {
            p->p++;
            if (bc->isf) { CV c = { true, true, 0, bc->f }; return c; }
            return cv_int(bc->i);
        }
    }
    return cv_bad();
}

static int bin_prec(Token *t) {
    if (t->kind != TK_OP) return -1;
    switch (t->op) {
    case OP2('|', '|'): return 1;
    case OP2('&', '&'): return 2;
    case '|': return 3;
    case '^': return 4;
    case '&': return 5;
    case OP2('=', '='): case OP2('!', '='): return 6;
    case '<': case '>': case OP2('<', '='): case OP2('>', '='): return 7;
    case OP2('<', '<'): case OP2('>', '>'): return 8;
    case '+': case '-': return 9;
    case '*': case '/': case '%': return 10;
    }
    return -1;
}

static CV cx_bin(P *p, int minp) {
    CV l = cx_primary(p);
    if (!l.ok) return l;
    for (;;) {
        Token *t = cur(p);
        int pr = bin_prec(t);
        if (pr < minp || pr < 0) return l;
        p->p++;
        CV r = cx_bin(p, pr + 1);
        if (!r.ok) return r;
        int op = t->op;
        if (l.f || r.f) {
            double a = cv_f(l), b = cv_f(r);
            CV c = { true, true, 0, 0 };
            switch (op) {
            case '+': c.d = a + b; break;
            case '-': c.d = a - b; break;
            case '*': c.d = a * b; break;
            case '/': if (b == 0) return cv_bad(); c.d = a / b; break;
            case '<': c = cv_int(a < b); break;
            case '>': c = cv_int(a > b); break;
            case OP2('<', '='): c = cv_int(a <= b); break;
            case OP2('>', '='): c = cv_int(a >= b); break;
            case OP2('=', '='): c = cv_int(a == b); break;
            case OP2('!', '='): c = cv_int(a != b); break;
            default: return cv_bad();
            }
            l = c;
            continue;
        }
        i64 a = l.i, b = r.i, v;
        switch (op) {
        case '+': v = a + b; break;
        case '-': v = a - b; break;
        case '*': v = a * b; break;
        case '/': if (!b) return cv_bad(); v = a / b; break;
        case '%': if (!b) return cv_bad(); v = a % b; break;
        case '&': v = a & b; break;
        case '|': v = a | b; break;
        case '^': v = a ^ b; break;
        case OP2('<', '<'): v = a << b; break;
        case OP2('>', '>'): v = a >> b; break;
        case '<': v = a < b; break;
        case '>': v = a > b; break;
        case OP2('<', '='): v = a <= b; break;
        case OP2('>', '='): v = a >= b; break;
        case OP2('=', '='): v = a == b; break;
        case OP2('!', '='): v = a != b; break;
        case OP2('&', '&'): v = a && b; break;
        case OP2('|', '|'): v = a || b; break;
        default: return cv_bad();
        }
        l = cv_int(v);
    }
}

static CV cx_ternary(P *p) {
    CV c = cx_bin(p, 1);
    if (!c.ok || !accept(p, '?')) return c;
    CV a = cx_ternary(p);
    if (!a.ok || !accept(p, ':')) return cv_bad();
    CV b = cx_ternary(p);
    if (!b.ok) return b;
    bool t = c.f ? c.d != 0 : c.i != 0;
    return t ? a : b;
}

// a constant expression that must be followed by one of the given terminators
static bool try_const(P *p, CV *out) {
    int save = p->p;
    CV c = cx_ternary(p);
    Token *t = cur(p);
    bool ends = t->kind == TK_EOF || is_op(t, ';') || is_op(t, ',') || is_op(t, '}') ||
                is_op(t, ']') || is_op(t, ':') || is_op(t, ')');
    if (!c.ok || !ends) {
        p->p = save;
        return false;
    }
    *out = c;
    return true;
}

static i64 const_int(P *p, const char *what) {
    CV c;
    Token *at = cur(p);
    if (!try_const(p, &c)) error_at(p, at, "%s must be a constant", what);
    return c.f ? (i64)c.d : c.i;
}

#include "clay_pp.inc"

// ================================================================ structs and enums

static Type *struct_type(P *p, Token *name, bool define) {
    Sym *y = ctx_find(p->ctx, name->s, name->len);
    if (y && y->kind == S_TYPE && !define) return y->type;
    Type *t = ctx_alloc(p->ctx, sizeof *t);
    StructDef *sd = ctx_alloc(p->ctx, sizeof *sd);
    name_of(name, sd->name, sizeof sd->name);
    t->kind = TY_STRUCT;
    t->st = sd;
    t->align = 1;
    y = ctx_add(p->ctx, name->s, name->len, S_TYPE);
    y->type = t;
    return t;
}

static Type *declarator_dims(P *p, Type *t);

static void compile_method(P *p, Type *cls);

// C++: is the member starting here a method? (a '(' before ';', '{' or '=')
static bool member_is_method(P *p, Type *st) {
    int i = p->p, depth = 0;
    if (is_op(cur(p), '~')) return true;
    for (; i < p->ntk && p->tk[i].kind != TK_EOF; i++) {
        Token *t = &p->tk[i];
        if (depth == 0 && (is_op(t, ';') || is_op(t, '{') || is_op(t, '=') || is_op(t, '}'))) return false;
        if (is_op(t, '[')) depth++;
        if (is_op(t, ']')) depth--;
        if (depth == 0 && is_op(t, '(')) return true;
    }
    (void)st;
    return false;
}

static void skip_member(P *p) {
    int depth = 0;
    for (; cur(p)->kind != TK_EOF; p->p++) {
        Token *t = cur(p);
        if (is_op(t, '(') || is_op(t, '[')) depth++;
        else if (is_op(t, ')') || is_op(t, ']')) depth--;
        else if (depth == 0 && is_op(t, ';')) { p->p++; return; }
        else if (depth == 0 && is_op(t, '{')) {
            int b = 0;
            for (; cur(p)->kind != TK_EOF; p->p++) {
                if (is_op(cur(p), '{')) b++;
                if (is_op(cur(p), '}') && --b == 0) { p->p++; break; }
            }
            accept(p, ';');
            return;
        }
    }
}

static void parse_struct_body(P *p, Type *st) {
    StructDef *sd = st->st;
    expect(p, '{');
    sd->nfields = 0;
    int off = 0, align = 1;
    int methods[64], nmethods = 0;
    while (!accept(p, '}')) {
        if (cur(p)->kind == TK_EOF) ERR("missing '}' at the end of %s", sd->name);
        if (p->lang == 2) {
            Token *t = cur(p);
            if ((is_id(t, "public") || is_id(t, "private") || is_id(t, "protected")) && is_op(peek(p, 1), ':')) {
                p->p += 2;
                continue;
            }
            if (is_id(t, "friend") || is_id(t, "using") || is_id(t, "typedef")) { skip_member(p); continue; }
            if (member_is_method(p, st)) {
                if (nmethods == 64) ERR("too many methods in %s", sd->name);
                methods[nmethods++] = p->p;
                skip_member(p);
                continue;
            }
        }
        Type *bt = base_type(p);
        for (;;) {
            Type *ft = pointers(p, bt);
            Token *nt = cur(p);
            if (nt->kind != TK_ID) ERR("expected a field name");
            p->p++;
            ft = declarator_dims(p, ft);
            if (ft->kind == TY_STRUCT && ft->st == sd) error_at(p, nt, "a struct cannot contain itself (use a pointer)");
            if (ft->kind == TY_VOID) error_at(p, nt, "a field cannot be void");
            if (ft->kind == TY_ARRAY && ft->len < 0) error_at(p, nt, "array fields need a size");
            if (sd->nfields == sd->cap) {
                int nc = sd->cap ? sd->cap * 2 : 8;
                Field *nf = ctx_alloc(p->ctx, sizeof(Field) * nc);
                if (sd->fields) memcpy(nf, sd->fields, sizeof(Field) * sd->nfields);
                sd->fields = nf;
                sd->cap = nc;
            }
            Field *f = &sd->fields[sd->nfields++];
            name_of(nt, f->name, sizeof f->name);
            f->type = ft;
            if (sd->is_union) {
                f->offset = 0;
                off = MAX(off, ft->size);
            } else {
                off = (off + ft->align - 1) / ft->align * ft->align;
                f->offset = off;
                off += ft->size;
            }
            align = MAX(align, ft->align);
            if (!accept(p, ',')) break;
        }
        expect(p, ';');
    }
    sd->align = align;
    sd->size = (off + align - 1) / align * align;
    if (sd->size == 0) sd->size = 0;
    sd->complete = true;
    st->size = sd->size;
    st->align = sd->align;
    // methods are compiled once every field is known
    if (nmethods) {
        int resume = p->p;
        for (int i = 0; i < nmethods; i++) {
            p->p = methods[i];
            compile_method(p, st);
        }
        p->p = resume;
    }
}

static void parse_enum_body(P *p) {
    expect(p, '{');
    i64 v = 0;
    while (!accept(p, '}')) {
        Token *nt = cur(p);
        if (nt->kind != TK_ID) ERR("expected a name in the enum");
        p->p++;
        if (accept(p, '=')) v = const_int(p, "an enum value");
        Sym *y = ctx_add(p->ctx, nt->s, nt->len, S_CONST);
        y->type = &T_int;
        y->val = v++;
        if (!accept(p, ',')) {
            expect(p, '}');
            break;
        }
    }
}

static Field *find_field(StructDef *sd, Token *t) {
    for (int i = 0; i < sd->nfields; i++)
        if ((int)strlen(sd->fields[i].name) == t->len && !strncmp(sd->fields[i].name, t->s, t->len))
            return &sd->fields[i];
    return NULL;
}

static Type *declarator_dims(P *p, Type *t) {
    int dims[8], nd = 0;
    while (accept(p, '[')) {
        if (nd == 8) ERR("too many array dimensions");
        if (accept(p, ']')) {
            if (nd) ERR("only the first array dimension can be left out");
            dims[nd++] = -1;
            continue;
        }
        i64 n = const_int(p, "an array size");
        if (n <= 0 || n > 100000000) ERR("bad array size %lld", n);
        dims[nd++] = (int)n;
        expect(p, ']');
    }
    for (int i = nd - 1; i >= 0; i--) t = array_of(p, t, dims[i]);
    return t;
}

// ================================================================ expressions

typedef struct {
    Type *t;
    bool lv;          // rax holds the address of the value
    bool assign;      // top operator was an assignment (REPL does not print it)
} V;

static V expr(P *p);
static V expr_assign(P *p);
static V unary(P *p);
static void statement(P *p);

static V rval(P *p, V v) {
    if (v.lv) {
        load(p, v.t);
        v.lv = false;
    }
    if (v.t->kind == TY_ARRAY) {
        v.t = ptr_to(p, v.t->base);
    }
    return v;
}

static V mkv(Type *t, bool lv) { V v = { t, lv, false }; return v; }

// rax (any scalar) -> 0 / 1 flags: leaves the value testable with test rax, rax
static void to_bool(P *p, Type *t) {
    if (t->kind == TY_FLOAT) {
        EMIT(0x66, 0x48, 0x0F, 0x6E, 0xC0);      // movq xmm0, rax
        EMIT(0x66, 0x0F, 0x57, 0xC9);            // xorpd xmm1, xmm1
        EMIT(0x66, 0x0F, 0x2E, 0xC1);            // ucomisd xmm0, xmm1
        EMIT(0x0F, 0x95, 0xC0);                  // setne al
        EMIT(0x0F, 0xB6, 0xC0);                  // movzx eax, al
    }
}

static void cond(P *p, V v, Token *at) {
    v = rval(p, v);
    if (!is_scalar(v.t)) error_at(p, at, "a condition must be a number or pointer");
    to_bool(p, v.t);
    test_rax(p);
}

static char *ctx_string(P *p, const char *s, int n) {
    char *d = ctx_alloc(p->ctx, n + 1);
    memcpy(d, s, n);
    d[n] = 0;
    return d;
}

// parses adjacent string literals, returns a persistent copy
static char *string_lit(P *p, int *len) {
    int total = 0, start = p->p;
    while (cur(p)->kind == TK_STR) { total += cur(p)->slen; p->p++; }
    char *d = ctx_alloc(p->ctx, total + 1);
    int o = 0;
    for (int i = start; i < p->p; i++) {
        memcpy(d + o, p->tk[i].str, p->tk[i].slen);
        o += p->tk[i].slen;
    }
    d[o] = 0;
    if (len) *len = total;
    return d;
}

static char spec_of(Type *t) {
    if (t->kind == TY_FLOAT) return 'f';
    if (t->kind == TY_VOID) return 'v';
    return 'i';
}

static Type *bi_type(P *p, char c) {
    switch (c) {
    case 'v': return &T_void;
    case 'f': return &T_float;
    case 's': return ptr_to(p, &T_u8);
    case 'p': return ptr_to(p, &T_u8);
    default: return &T_int;
    }
}

static V call_builtin(P *p, const Builtin *b, Token *name, bool parens) {
    int n = 0;
    const char *ps = b->params;
    int required = 0, fixed = 0;
    bool variadic = false, opt = false;
    for (const char *q = ps; *q; q++) {
        if (*q == '|') opt = true;
        else if (*q == '.') variadic = true;
        else { fixed++; if (!opt) required++; }
    }
    if (parens && !accept(p, ')')) {
        for (;;) {
            Token *at = cur(p);
            V v = rval(p, expr_assign(p));
            if (v.t->kind == TY_VOID) error_at(p, at, "this has no value");
            if (v.t->kind == TY_STRUCT) error_at(p, at, "pass a pointer to the struct (&x)");
            // find the spec for argument n
            char spec = 'a';
            int k = 0;
            for (const char *q = ps; *q; q++) {
                if (*q == '|' || *q == '.') continue;
                if (k == n) { spec = *q; break; }
                k++;
            }
            if (n >= fixed && !variadic) error_at(p, at, "too many arguments to %s (it takes %d)", b->name, fixed);
            if (spec == 'f') convert(p, v.t, &T_float, at);
            else if (spec == 'i') {
                if (v.t->kind == TY_FLOAT) float_to_int(p);
            } else if (spec == 's' || spec == 'p') {
                if (v.t->kind == TY_FLOAT) error_at(p, at, "%s wants a pointer here, not a float", b->name);
            }
            push_rax(p);
            n++;
            if (accept(p, ')')) break;
            expect(p, ',');
        }
    }
    if (n < required) error_at(p, name, "%s needs %d argument%s", b->name, required, required == 1 ? "" : "s");
    EMIT(0x48, 0x89, 0xE1);                      // mov rcx, rsp
    eb(p, 0xBA); e32(p, (u32)n);                 // mov edx, n
    EMIT(0x48, 0x89, 0xE3);                      // mov rbx, rsp
    EMIT(0x48, 0x83, 0xE4, 0xF0);                // and rsp, -16
    EMIT(0x48, 0x83, 0xEC, 0x20);                // sub rsp, 32
    mov_rax64(p, (u64)b->fn);
    EMIT(0xFF, 0xD0);                            // call rax
    EMIT(0x48, 0x89, 0xDC);                      // mov rsp, rbx
    if (n) { EMIT(0x48, 0x81, 0xC4); e32(p, (u32)(n * 8)); }
    return mkv(bi_type(p, b->ret), false);
}

// calls a built-in whose n arguments are already pushed (first argument first)
static void emit_bicall(P *p, BiFn fn, int n) {
    EMIT(0x48, 0x89, 0xE1);                      // mov rcx, rsp
    eb(p, 0xBA); e32(p, (u32)n);                 // mov edx, n
    EMIT(0x48, 0x89, 0xE3);                      // mov rbx, rsp
    EMIT(0x48, 0x83, 0xE4, 0xF0);                // and rsp, -16
    EMIT(0x48, 0x83, 0xEC, 0x20);                // sub rsp, 32
    mov_rax64(p, (u64)fn);
    EMIT(0xFF, 0xD0);                            // call rax
    EMIT(0x48, 0x89, 0xDC);                      // mov rsp, rbx
    if (n) { EMIT(0x48, 0x81, 0xC4); e32(p, (u32)(n * 8)); }
}

static void bicall(P *p, const char *name, int n) {
    const Builtin *b = find_builtin(name, (int)strlen(name));
    if (!b) error_at(p, cur(p), "internal: no built-in %s", name);
    emit_bicall(p, b->fn, n);
}

static Sym *find_method(P *p, Type *cls, const char *name, int len) {
    if (!cls || cls->kind != TY_STRUCT) return NULL;
    char full[112];
    snprintf(full, sizeof full, "%s::%.*s", cls->st->name, len, name);
    Sym *y = ctx_find(p->ctx, full, (int)strlen(full));
    return y && y->kind == S_FUNC ? y : NULL;
}

// rax = this (inside a method)
static void load_this(P *p) {
    Local *l = find_local(p, "this", 4);
    if (!l) error_at(p, cur(p), "'this' only exists inside methods");
    EMIT(0x48, 0x8B, 0x85); e32(p, (u32)l->sym.val);    // mov rax, [rbp + off]
}

// has_this: rax holds the object, passed as the hidden first argument
static V call_func(P *p, FuncInfo *f, Token *name, bool parens, bool has_this) {
    int n = 0;
    if (has_this) {
        push_rax(p);
        n = 1;
    }
    if (parens && !accept(p, ')')) {
        for (;;) {
            Token *at = cur(p);
            if (n >= f->np) error_at(p, at, "too many arguments to %s (it takes %d)", f->name, f->np - (has_this ? 1 : 0));
            if (f->is_ref[n]) {
                V v = expr_assign(p);
                if (!v.lv && v.t->kind != TY_ARRAY) error_at(p, at, "%s needs a variable here (it takes a reference)", f->name);
                push_rax(p);
                n++;
                if (accept(p, ')')) break;
                expect(p, ',');
                continue;
            }
            V v = rval(p, expr_assign(p));
            if (v.t->kind == TY_STRUCT) error_at(p, at, "pass a pointer to the struct (&x)");
            convert(p, v.t, f->pt[n], at);
            push_rax(p);
            n++;
            if (accept(p, ')')) break;
            expect(p, ',');
        }
    }
    for (; n < f->np; n++) {
        if (!f->hasdef[n]) error_at(p, name, "%s needs %d argument%s", f->name, f->np, f->np == 1 ? "" : "s");
        mov_rax(p, f->defv[n]);
        push_rax(p);
    }
    mov_rax64(p, (u64)f->slot);
    EMIT(0xFF, 0x10);                            // call [rax]
    if (n) { EMIT(0x48, 0x81, 0xC4); e32(p, (u32)(n * 8)); }
    return mkv(f->ret, false);
}

static V primary(P *p) {
    Token *t = cur(p);
    if (t->kind == TK_INT) {
        p->p++;
        mov_rax(p, t->ival);
        return mkv(&T_int, false);
    }
    if (t->kind == TK_FLOAT) {
        p->p++;
        mov_rax(p, f_to_bits(t->fval));
        return mkv(&T_float, false);
    }
    if (t->kind == TK_STR) {
        char *s = string_lit(p, NULL);
        mov_rax64(p, (u64)s);
        return mkv(ptr_to(p, &T_u8), false);
    }
    if (is_op(t, '(')) {
        p->p++;
        V v = expr(p);
        expect(p, ')');
        v.assign = false;
        return v;
    }
    if (t->kind != TK_ID) {
        if (t->kind == TK_EOF) ERR("the code ended in the middle of an expression");
        ERR("unexpected '%.*s'", t->len, t->s);
    }
    p->p++;
    if (is_id(t, "true")) { mov_rax(p, 1); return mkv(&T_int, false); }
    if (is_id(t, "false")) { mov_rax(p, 0); return mkv(&T_int, false); }
    if (is_id(t, "NULL") || is_id(t, "null") || is_id(t, "nullptr")) { mov_rax(p, 0); return mkv(ptr_to(p, &T_void), false); }
    Local *l = find_local(p, t->s, t->len);
    if (l) {
        if (l->sym.is_static) {
            mov_rax64(p, (u64)l->sym.val);
            return mkv(l->sym.type, true);
        }
        if (l->sym.ref) {
            EMIT(0x48, 0x8B, 0x85);              // mov rax, [rbp + off]: the referenced address
            e32(p, (u32)l->sym.val);
            return mkv(l->sym.type->base, true);
        }
        EMIT(0x48, 0x8D, 0x85);                  // lea rax, [rbp + off]
        e32(p, (u32)l->sym.val);
        return mkv(l->sym.type, true);
    }
    if (p->cur_class) {
        // inside a method: fields and methods of this object
        Field *f = find_field(p->cur_class->st, t);
        if (f) {
            load_this(p);
            if (f->offset) { EMIT(0x48, 0x05); e32(p, (u32)f->offset); }
            return mkv(f->type, true);
        }
        Sym *m = find_method(p, p->cur_class, t->s, t->len);
        if (m) {
            load_this(p);
            bool parens = accept(p, '(');
            return call_func(p, m->fn, t, parens, true);
        }
    }
    if (p->lang == 2 && is_id(t, "getline") && is_op(cur(p), '(')) {
        // getline(cin, s)
        p->p++;
        if (!accept_id(p, "cin")) ERR("getline needs cin as its first argument");
        expect(p, ',');
        Token *at = cur(p);
        V v = unary(p);
        if (!v.lv) error_at(p, at, "getline needs a variable");
        push_rax(p);
        bicall(p, "__getline", 0);
        pop_rcx(p);
        EMIT(0x48, 0x89, 0x01);                  // mov [rcx], rax
        expect(p, ')');
        return mkv(&T_void, false);
    }
    Sym *y = ctx_find(p->ctx, t->s, t->len);
    if (y) {
        switch (y->kind) {
        case S_GLOBAL:
            mov_rax64(p, (u64)y->val);
            return mkv(y->type, true);
        case S_CONST:
            mov_rax(p, y->val);
            return mkv(y->type, false);
        case S_FUNC: {
            bool parens = accept(p, '(');
            return call_func(p, y->fn, t, parens, false);
        }
        case S_TYPE:
            p->p--;
            ERR("'%.*s' is a type, not a value", t->len, t->s);
        }
    }
    const Builtin *b = find_builtin(t->s, t->len);
    if (b) {
        bool parens = accept(p, '(');
        return call_builtin(p, b, t, parens);
    }
    const BiConst *bc = find_const(t->s, t->len);
    if (bc) {
        if (bc->isf) { mov_rax(p, f_to_bits(bc->f)); return mkv(&T_float, false); }
        mov_rax(p, bc->i);
        return mkv(&T_int, false);
    }
    p->p--;
    ERR("'%.*s' is not defined", t->len, t->s);
}

static V postfix(P *p) {
    V v = primary(p);
    for (;;) {
        Token *t = cur(p);
        if (is_op(t, '[')) {
            p->p++;
            v = rval(p, v);
            if (v.t->kind != TY_PTR) error_at(p, t, "only arrays and pointers can be indexed");
            Type *et = v.t->base;
            if (et->kind == TY_VOID) error_at(p, t, "cannot index a void pointer");
            push_rax(p);
            Token *at = cur(p);
            V i = rval(p, expr(p));
            if (i.t->kind != TY_INT) error_at(p, at, "an index must be an integer");
            expect(p, ']');
            if (et->size != 1) { EMIT(0x48, 0x69, 0xC0); e32(p, (u32)et->size); }
            pop_rcx(p);
            EMIT(0x48, 0x01, 0xC8);              // add rax, rcx
            v = mkv(et, true);
        } else if (is_op(t, '.') || is_op(t, OP2('-', '>'))) {
            p->p++;
            Token *ft = cur(p);
            if (ft->kind != TK_ID) ERR("expected a field name");
            p->p++;
            if (v.t->is_str && is_op(t, '.')) {
                v = rval(p, v);
                push_rax(p);
                expect(p, '(');
                if (is_id(ft, "length") || is_id(ft, "size")) { expect(p, ')'); bicall(p, "__strlen0", 1); v = mkv(&T_int, false); }
                else if (is_id(ft, "c_str") || is_id(ft, "data")) { expect(p, ')'); pop_rax(p); v = mkv(ptr_to(p, &T_u8), false); }
                else if (is_id(ft, "empty")) { expect(p, ')'); bicall(p, "__strlen0", 1); EMIT(0x48, 0x85, 0xC0, 0x0F, 0x94, 0xC0, 0x0F, 0xB6, 0xC0); v = mkv(&T_bool, false); }
                else if (is_id(ft, "substr")) {
                    int k = 1;
                    if (!accept(p, ')')) {
                        for (;;) { V a = rval(p, expr_assign(p)); (void)a; push_rax(p); k++; if (accept(p, ')')) break; expect(p, ','); }
                    }
                    bicall(p, "StrSub", k);
                    v = mkv(&T_string, false);
                } else if (is_id(ft, "find")) {
                    V a = rval(p, expr_assign(p));
                    (void)a;
                    push_rax(p);
                    expect(p, ')');
                    bicall(p, "__strfind", 2);
                    v = mkv(&T_int, false);
                } else if (is_id(ft, "at")) {
                    V a = rval(p, expr_assign(p));
                    (void)a;
                    expect(p, ')');
                    pop_rcx(p);
                    EMIT(0x48, 0x01, 0xC8);          // add rax, rcx
                    v = mkv(&T_u8, true);
                } else {
                    error_at(p, ft, "string has no method '%.*s'", ft->len, ft->s);
                }
                continue;
            }
            Type *st = v.t;
            if (st->kind == TY_PTR) {
                v = rval(p, v);
                st = v.t->base;
            } else if (is_op(t, OP2('-', '>'))) {
                error_at(p, t, "'->' needs a pointer (use '.')");
            } else if (!v.lv) {
                error_at(p, t, "'.' needs a struct");
            }
            if (st->kind != TY_STRUCT) error_at(p, t, "this is not a struct");
            Sym *meth = find_method(p, st, ft->s, ft->len);
            if (meth && is_op(cur(p), '(')) {
                p->p++;
                v = call_func(p, meth->fn, ft, true, true);
                continue;
            }
            Field *f = find_field(st->st, ft);
            if (!f) error_at(p, ft, "%s has no field '%.*s'", st->st->name, ft->len, ft->s);
            if (f->offset) { EMIT(0x48, 0x05); e32(p, (u32)f->offset); }
            v = mkv(f->type, true);
        } else if (is_op(t, OP2('+', '+')) || is_op(t, OP2('-', '-'))) {
            p->p++;
            if (!v.lv || !is_scalar(v.t)) error_at(p, t, "++ and -- need a variable");
            bool inc = t->op == OP2('+', '+');
            push_rax(p);
            load(p, v.t);
            push_rax(p);
            if (v.t->kind == TY_FLOAT) {
                EMIT(0x66, 0x48, 0x0F, 0x6E, 0xC0);      // movq xmm0, rax
                mov_rax(p, f_to_bits(1.0));
                EMIT(0x66, 0x48, 0x0F, 0x6E, 0xC8);      // movq xmm1, rax
                if (inc) EMIT(0xF2, 0x0F, 0x58, 0xC1); else EMIT(0xF2, 0x0F, 0x5C, 0xC1);
                EMIT(0x66, 0x48, 0x0F, 0x7E, 0xC0);      // movq rax, xmm0
            } else {
                int step = v.t->kind == TY_PTR ? MAX(1, v.t->base->size) : 1;
                EMIT(0x48, 0x05); e32(p, (u32)(inc ? step : -step));
            }
            EMIT(0x48, 0x8B, 0x4C, 0x24, 0x08);          // mov rcx, [rsp + 8]
            store(p, v.t);
            pop_rax(p);
            pop_rcx(p);
            v = mkv(v.t, false);
            v.assign = true;
        } else {
            return v;
        }
    }
}

static V unary(P *p) {
    Token *t = cur(p);
    if (p->lang == 2 && is_id(t, "new")) {
        p->p++;
        Type *ty = pointers(p, base_type(p));
        if (ty == &T_auto || ty->kind == TY_VOID) error_at(p, t, "new needs a type");
        if (accept(p, '[')) {
            V n = rval(p, expr(p));
            (void)n;
            expect(p, ']');
            if (ty->size != 1) { EMIT(0x48, 0x69, 0xC0); e32(p, (u32)ty->size); }
            push_rax(p);
            bicall(p, "MAlloc", 1);
            return mkv(ptr_to(p, ty), false);
        }
        mov_rax(p, MAX(ty->size, 1));
        push_rax(p);
        bicall(p, "MAlloc", 1);
        Sym *ctor = ty->kind == TY_STRUCT ? find_method(p, ty, ty->st->name, (int)strlen(ty->st->name)) : NULL;
        if (ctor) {
            push_rax(p);                             // keep the new object
            bool parens = accept(p, '(');
            call_func(p, ctor->fn, t, parens, true);
            pop_rax(p);
        } else if (accept(p, '(')) {
            if (!accept(p, ')')) {
                push_rax(p);
                Token *at = cur(p);
                V v = rval(p, expr_assign(p));
                convert(p, v.t, ty, at);
                EMIT(0x48, 0x8B, 0x0C, 0x24);        // mov rcx, [rsp]
                store(p, ty);
                pop_rax(p);
                expect(p, ')');
            }
        }
        return mkv(ptr_to(p, ty), false);
    }
    if (p->lang == 2 && is_id(t, "delete")) {
        p->p++;
        if (accept(p, '[')) expect(p, ']');
        V v = rval(p, unary(p));
        if (v.t->kind == TY_PTR && v.t->base->kind == TY_STRUCT) {
            Type *cls = v.t->base;
            char dn[64];
            snprintf(dn, sizeof dn, "~%s", cls->st->name);
            Sym *dtor = find_method(p, cls, dn, (int)strlen(dn));
            if (dtor) {
                push_rax(p);
                call_func(p, dtor->fn, t, false, true);
                pop_rax(p);
            }
        }
        push_rax(p);
        bicall(p, "__free0", 1);
        return mkv(&T_void, false);
    }
    if (t->kind == TK_OP) {
        switch (t->op) {
        case '-': {
            p->p++;
            V v = rval(p, unary(p));
            if (!is_num(v.t)) error_at(p, t, "'-' needs a number");
            if (v.t->kind == TY_FLOAT) EMIT(0x48, 0x0F, 0xBA, 0xF8, 0x3F);   // btc rax, 63
            else EMIT(0x48, 0xF7, 0xD8);                                      // neg rax
            return mkv(v.t->kind == TY_FLOAT ? &T_float : &T_int, false);
        }
        case '+': {
            p->p++;
            V v = rval(p, unary(p));
            return v;
        }
        case '!': {
            p->p++;
            Token *at = cur(p);
            V v = unary(p);
            cond(p, v, at);
            EMIT(0x0F, 0x94, 0xC0, 0x0F, 0xB6, 0xC0);     // sete al; movzx eax, al
            return mkv(&T_int, false);
        }
        case '~': {
            p->p++;
            V v = rval(p, unary(p));
            if (v.t->kind != TY_INT) error_at(p, t, "'~' needs an integer");
            EMIT(0x48, 0xF7, 0xD0);
            return mkv(&T_int, false);
        }
        case '*': {
            p->p++;
            V v = rval(p, unary(p));
            if (v.t->kind != TY_PTR) error_at(p, t, "'*' needs a pointer");
            if (v.t->base->kind == TY_VOID) error_at(p, t, "cannot read through a void pointer");
            return mkv(v.t->base, true);
        }
        case '&': {
            p->p++;
            V v = unary(p);
            if (!v.lv) {
                if (v.t->kind == TY_ARRAY) return mkv(ptr_to(p, v.t->base), false);
                error_at(p, t, "'&' needs a variable");
            }
            if (v.t->kind == TY_ARRAY) return mkv(ptr_to(p, v.t->base), false);
            return mkv(ptr_to(p, v.t), false);
        }
        case OP2('+', '+'):
        case OP2('-', '-'): {
            p->p++;
            V v = unary(p);
            if (!v.lv || !is_scalar(v.t)) error_at(p, t, "++ and -- need a variable");
            bool inc = t->op == OP2('+', '+');
            push_rax(p);
            load(p, v.t);
            if (v.t->kind == TY_FLOAT) {
                EMIT(0x66, 0x48, 0x0F, 0x6E, 0xC0);
                mov_rax(p, f_to_bits(1.0));
                EMIT(0x66, 0x48, 0x0F, 0x6E, 0xC8);
                if (inc) EMIT(0xF2, 0x0F, 0x58, 0xC1); else EMIT(0xF2, 0x0F, 0x5C, 0xC1);
                EMIT(0x66, 0x48, 0x0F, 0x7E, 0xC0);
            } else {
                int step = v.t->kind == TY_PTR ? MAX(1, v.t->base->size) : 1;
                EMIT(0x48, 0x05); e32(p, (u32)(inc ? step : -step));
            }
            pop_rcx(p);
            store(p, v.t);
            V r = mkv(v.t, false);
            r.assign = true;
            return r;
        }
        case '(': {
            // cast?
            int save = p->p;
            p->p++;
            if (is_type_start(p)) {
                Type *ty = pointers(p, base_type(p));
                expect(p, ')');
                V v = rval(p, unary(p));
                if (ty->kind == TY_STRUCT || ty->kind == TY_VOID) {
                    if (ty->kind == TY_VOID) return mkv(&T_void, false);
                    error_at(p, t, "cannot cast to a struct");
                }
                if (ty->kind == TY_FLOAT) {
                    if (v.t->kind == TY_INT) int_to_float(p);
                    else if (v.t->kind != TY_FLOAT) error_at(p, t, "cannot turn a pointer into a float");
                    return mkv(&T_float, false);
                }
                if (v.t->kind == TY_FLOAT) float_to_int(p);
                if (ty->kind == TY_INT) {
                    switch (ty->size) {
                    case 1: if (ty->uns) EMIT(0x0F, 0xB6, 0xC0); else EMIT(0x48, 0x0F, 0xBE, 0xC0); break;
                    case 2: if (ty->uns) EMIT(0x0F, 0xB7, 0xC0); else EMIT(0x48, 0x0F, 0xBF, 0xC0); break;
                    case 4: if (ty->uns) EMIT(0x89, 0xC0); else EMIT(0x48, 0x63, 0xC0); break;
                    }
                }
                return mkv(ty, false);
            }
            p->p = save;
            break;
        }
        }
    }
    if (is_id(t, "sizeof")) {
        p->p++;
        bool paren = accept(p, '(');
        Type *ty;
        if (paren && is_type_start(p)) {
            ty = pointers(p, base_type(p));
            ty = declarator_dims(p, ty);
        } else {
            int mark = here(p);
            V v = paren ? expr(p) : unary(p);
            p->e->len = mark;                    // throw the code away, keep the type
            ty = v.t;
        }
        if (paren) expect(p, ')');
        mov_rax(p, ty->size);
        return mkv(&T_int, false);
    }
    return postfix(p);
}

// rax = left, rcx = right
static Type *binop(P *p, int op, Type *lt, Type *rt, Token *at) {
    if (p->lang == 2 && (lt->is_str || rt->is_str)) {
        bool cmpop = op == '<' || op == '>' || op == OP2('<', '=') || op == OP2('>', '=') ||
                     op == OP2('=', '=') || op == OP2('!', '=');
        if (op == '+') {
            push_rax(p);
            EMIT(0x51);                              // push rcx
            bicall(p, is_ptrish(lt) && is_ptrish(rt) ? "__strjoin" : is_ptrish(lt) ? "__strjoinc" : "__strjoinc_l", 2);
            return &T_string;
        }
        if (cmpop && is_ptrish(lt) && is_ptrish(rt)) {
            push_rax(p);
            EMIT(0x51);
            bicall(p, "__strcmp0", 2);
            EMIT(0x31, 0xC9);                        // xor ecx, ecx
            return binop(p, op, &T_int, &T_int, at);
        }
    }
    bool fl = lt->kind == TY_FLOAT || rt->kind == TY_FLOAT;
    bool cmp = op == '<' || op == '>' || op == OP2('<', '=') || op == OP2('>', '=') ||
               op == OP2('=', '=') || op == OP2('!', '=');
    if (lt->kind == TY_STRUCT || rt->kind == TY_STRUCT || lt->kind == TY_VOID || rt->kind == TY_VOID)
        error_at(p, at, "these values cannot be used with this operator");
    if (fl) {
        if (is_ptrish(lt) || is_ptrish(rt)) error_at(p, at, "cannot mix pointers and floats");
        if (lt->kind == TY_INT) EMIT(0xF2, 0x48, 0x0F, 0x2A, 0xC0);       // cvtsi2sd xmm0, rax
        else EMIT(0x66, 0x48, 0x0F, 0x6E, 0xC0);                           // movq xmm0, rax
        if (rt->kind == TY_INT) EMIT(0xF2, 0x48, 0x0F, 0x2A, 0xC9);       // cvtsi2sd xmm1, rcx
        else EMIT(0x66, 0x48, 0x0F, 0x6E, 0xC9);                           // movq xmm1, rcx
        if (cmp) {
            EMIT(0x66, 0x0F, 0x2E, 0xC1);                                  // ucomisd xmm0, xmm1
            u8 cc;
            switch (op) {
            case '<': cc = 0x92; break;
            case '>': cc = 0x97; break;
            case OP2('<', '='): cc = 0x96; break;
            case OP2('>', '='): cc = 0x93; break;
            case OP2('=', '='): cc = 0x94; break;
            default: cc = 0x95; break;
            }
            eb(p, 0x0F); eb(p, cc); eb(p, 0xC0);
            EMIT(0x0F, 0xB6, 0xC0);
            return &T_int;
        }
        switch (op) {
        case '+': EMIT(0xF2, 0x0F, 0x58, 0xC1); break;
        case '-': EMIT(0xF2, 0x0F, 0x5C, 0xC1); break;
        case '*': EMIT(0xF2, 0x0F, 0x59, 0xC1); break;
        case '/': EMIT(0xF2, 0x0F, 0x5E, 0xC1); break;
        case '%': {
            // a - trunc(a / b) * b
            EMIT(0xF2, 0x0F, 0x10, 0xD0);                                  // movsd xmm2, xmm0
            EMIT(0xF2, 0x0F, 0x5E, 0xD1);                                  // divsd xmm2, xmm1
            EMIT(0xF2, 0x48, 0x0F, 0x2C, 0xC2);                            // cvttsd2si rax, xmm2
            EMIT(0xF2, 0x48, 0x0F, 0x2A, 0xD0);                            // cvtsi2sd xmm2, rax
            EMIT(0xF2, 0x0F, 0x59, 0xD1);                                  // mulsd xmm2, xmm1
            EMIT(0xF2, 0x0F, 0x5C, 0xC2);                                  // subsd xmm0, xmm2
            break;
        }
        default: error_at(p, at, "this operator does not work on floats");
        }
        EMIT(0x66, 0x48, 0x0F, 0x7E, 0xC0);                                // movq rax, xmm0
        return &T_float;
    }
    bool uns = (lt->kind == TY_INT && lt->size == 8 && lt->uns) || (rt->kind == TY_INT && rt->size == 8 && rt->uns) ||
               is_ptrish(lt) || is_ptrish(rt);
    if (cmp) {
        EMIT(0x48, 0x39, 0xC8);                                            // cmp rax, rcx
        u8 cc;
        switch (op) {
        case '<': cc = uns ? 0x92 : 0x9C; break;
        case '>': cc = uns ? 0x97 : 0x9F; break;
        case OP2('<', '='): cc = uns ? 0x96 : 0x9E; break;
        case OP2('>', '='): cc = uns ? 0x93 : 0x9D; break;
        case OP2('=', '='): cc = 0x94; break;
        default: cc = 0x95; break;
        }
        eb(p, 0x0F); eb(p, cc); eb(p, 0xC0);
        EMIT(0x0F, 0xB6, 0xC0);
        return &T_int;
    }
    if (op == '+' || op == '-') {
        bool lp = is_ptrish(lt), rp = is_ptrish(rt);
        if (lp && rp) {
            if (op == '+') error_at(p, at, "cannot add two pointers");
            EMIT(0x48, 0x29, 0xC8);                                        // sub rax, rcx
            int sz = MAX(1, lt->base->size);
            if (sz > 1) {
                EMIT(0x48, 0x99);                                          // cqo
                EMIT(0x48, 0xC7, 0xC1); e32(p, (u32)sz);                   // mov rcx, sz
                EMIT(0x48, 0xF7, 0xF9);                                    // idiv rcx
            }
            return &T_int;
        }
        if (lp) {
            int sz = MAX(1, lt->base->size);
            if (sz > 1) { EMIT(0x48, 0x69, 0xC9); e32(p, (u32)sz); }       // imul rcx, rcx, sz
            if (op == '+') EMIT(0x48, 0x01, 0xC8); else EMIT(0x48, 0x29, 0xC8);
            return lt->kind == TY_ARRAY ? ptr_to(p, lt->base) : lt;
        }
        if (rp) {
            if (op == '-') error_at(p, at, "cannot subtract a pointer from a number");
            int sz = MAX(1, rt->base->size);
            if (sz > 1) { EMIT(0x48, 0x69, 0xC0); e32(p, (u32)sz); }
            EMIT(0x48, 0x01, 0xC8);
            return rt->kind == TY_ARRAY ? ptr_to(p, rt->base) : rt;
        }
        if (op == '+') EMIT(0x48, 0x01, 0xC8); else EMIT(0x48, 0x29, 0xC8);
        return uns ? &T_u64 : &T_int;
    }
    if (is_ptrish(lt) || is_ptrish(rt)) {
        if (op != '&' && op != '|' && op != '^') error_at(p, at, "this operator does not work on pointers");
    }
    switch (op) {
    case '*': EMIT(0x48, 0x0F, 0xAF, 0xC1); break;
    case '/': case '%':
        if (uns) EMIT(0x31, 0xD2, 0x48, 0xF7, 0xF1);                       // xor edx,edx; div rcx
        else EMIT(0x48, 0x99, 0x48, 0xF7, 0xF9);                           // cqo; idiv rcx
        if (op == '%') EMIT(0x48, 0x89, 0xD0);                             // mov rax, rdx
        break;
    case '&': EMIT(0x48, 0x21, 0xC8); break;
    case '|': EMIT(0x48, 0x09, 0xC8); break;
    case '^': EMIT(0x48, 0x31, 0xC8); break;
    case OP2('<', '<'): EMIT(0x48, 0xD3, 0xE0); break;
    case OP2('>', '>'): if (uns) EMIT(0x48, 0xD3, 0xE8); else EMIT(0x48, 0xD3, 0xF8); break;
    default: error_at(p, at, "unknown operator");
    }
    return uns ? &T_u64 : &T_int;
}

static V binary(P *p, int minp) {
    V l = unary(p);
    for (;;) {
        Token *t = cur(p);
        int pr = bin_prec(t);
        if (pr < minp || pr < 0) return l;
        p->p++;
        int op = t->op;
        if (op == OP2('&', '&') || op == OP2('|', '|')) {
            cond(p, l, t);
            int j1 = op == OP2('&', '&') ? jz_fwd(p) : jnz_fwd(p);
            Token *at = cur(p);
            V r = binary(p, pr + 1);
            cond(p, r, at);
            int j2 = op == OP2('&', '&') ? jz_fwd(p) : jnz_fwd(p);
            mov_rax(p, op == OP2('&', '&') ? 1 : 0);
            int j3 = jmp_fwd(p);
            patch_here(p, j1);
            patch_here(p, j2);
            mov_rax(p, op == OP2('&', '&') ? 0 : 1);
            patch_here(p, j3);
            l = mkv(&T_int, false);
            continue;
        }
        l = rval(p, l);
        push_rax(p);
        V r = rval(p, binary(p, pr + 1));
        EMIT(0x48, 0x89, 0xC1);                  // mov rcx, rax
        pop_rax(p);
        l = mkv(binop(p, op, l.t, r.t, t), false);
    }
}

static V ternary(P *p) {
    Token *t0 = cur(p);
    V c = binary(p, 1);
    Token *q = cur(p);
    if (!is_op(q, '?')) return c;
    p->p++;
    cond(p, c, t0);
    int jelse = jz_fwd(p);
    V a = rval(p, expr_assign(p));
    int fix = here(p);
    for (int i = 0; i < 10; i++) eb(p, 0x90);   // room for int->float
    int jend = jmp_fwd(p);
    expect(p, ':');
    patch_here(p, jelse);
    Token *at = cur(p);
    V b = rval(p, ternary(p));
    Type *rt = a.t;
    if (a.t->kind == TY_FLOAT && b.t->kind == TY_INT) {
        int_to_float(p);
    } else if (a.t->kind == TY_INT && b.t->kind == TY_FLOAT) {
        static const u8 conv[10] = { 0xF2, 0x48, 0x0F, 0x2A, 0xC0, 0x66, 0x48, 0x0F, 0x7E, 0xC0 };
        memcpy(p->e->buf + fix, conv, 10);
        rt = &T_float;
    } else if (a.t->kind != b.t->kind && !(is_ptrish(a.t) && b.t->kind == TY_INT) && !(is_ptrish(b.t) && a.t->kind == TY_INT)) {
        error_at(p, at, "both sides of ?: must have the same kind of value");
    } else if (a.t->kind == TY_INT && is_ptrish(b.t)) {
        rt = b.t;
    }
    patch_here(p, jend);
    return mkv(rt, false);
}

static V expr_assign(P *p) {
    V l = ternary(p);
    Token *t = cur(p);
    if (t->kind != TK_OP) return l;
    int op = t->op;
    int bop = 0;
    switch (op) {
    case '=': break;
    case OP2('+', '='): bop = '+'; break;
    case OP2('-', '='): bop = '-'; break;
    case OP2('*', '='): bop = '*'; break;
    case OP2('/', '='): bop = '/'; break;
    case OP2('%', '='): bop = '%'; break;
    case OP2('&', '='): bop = '&'; break;
    case OP2('|', '='): bop = '|'; break;
    case OP2('^', '='): bop = '^'; break;
    case OP3('<', '<', '='): bop = OP2('<', '<'); break;
    case OP3('>', '>', '='): bop = OP2('>', '>'); break;
    default: return l;
    }
    p->p++;
    if (!l.lv) error_at(p, t, "the left side of '=' must be a variable");
    if (l.t->kind == TY_ARRAY) error_at(p, t, "cannot assign to a whole array (copy it with MemCpy)");
    push_rax(p);
    if (op == '=') {
        Token *at = cur(p);
        V r = expr_assign(p);
        if (l.t->kind == TY_STRUCT) {
            if (r.t->kind != TY_STRUCT || r.t->st != l.t->st) error_at(p, at, "both sides must be the same struct");
            if (!r.lv) error_at(p, at, "expected a struct variable");
        } else {
            r = rval(p, r);
            if (r.t->kind == TY_VOID) error_at(p, at, "this has no value");
            convert(p, r.t, l.t, at);
        }
        pop_rcx(p);
        store(p, l.t);
    } else {
        if (!is_scalar(l.t)) error_at(p, t, "this operator needs a number");
        load(p, l.t);
        push_rax(p);
        Token *at = cur(p);
        V r = rval(p, expr_assign(p));
        EMIT(0x48, 0x89, 0xC1);
        pop_rax(p);
        Type *rt = binop(p, bop, l.t, r.t, at);
        convert(p, rt, l.t, at);
        pop_rcx(p);
        store(p, l.t);
    }
    V r = mkv(l.t, false);
    if (l.t->kind == TY_STRUCT) r.lv = true;   // rax = destination address
    r.assign = true;
    return r;
}

static V expr(P *p) {
    V v = expr_assign(p);
    while (accept(p, ',')) {
        v = expr_assign(p);
        v.assign = true;
    }
    return v;
}

// ================================================================ declarations

static void zero_local(P *p, int off, int size) {
    EMIT(0x48, 0x8D, 0xBD); e32(p, (u32)off);                // lea rdi, [rbp + off]
    EMIT(0x31, 0xC0);                                        // xor eax, eax
    eb(p, 0xB9); e32(p, (u32)size);                          // mov ecx, size
    EMIT(0xF3, 0xAA);                                        // rep stosb
}

// address of the object in rax is pushed by the caller: [rsp] = base address
static void init_runtime(P *p, Type *t, int off);

static void addr_push(P *p, int off) {
    EMIT(0x48, 0x8B, 0x04, 0x24);                            // mov rax, [rsp]
    if (off) { EMIT(0x48, 0x05); e32(p, (u32)off); }
    push_rax(p);
}

static int count_init(P *p) {
    // counts the elements of the brace list starting at the current '{'
    int depth = 0, n = 0, i = p->p;
    bool any = false;
    for (; i < p->ntk; i++) {
        Token *t = &p->tk[i];
        if (t->kind == TK_EOF) break;
        if (is_op(t, '{') || is_op(t, '(') || is_op(t, '[')) {
            if (depth == 1 && !any) { any = true; }
            depth++;
            continue;
        }
        if (is_op(t, '}') || is_op(t, ')') || is_op(t, ']')) {
            depth--;
            if (depth == 0) break;
            continue;
        }
        if (depth == 1) {
            if (is_op(t, ',')) { if (any) n++; any = false; }
            else any = true;
        }
    }
    if (any) n++;
    return n;
}

static void init_runtime(P *p, Type *t, int off) {
    Token *at = cur(p);
    if (is_op(at, '{')) {
        p->p++;
        if (t->kind == TY_ARRAY) {
            int i = 0;
            while (!accept(p, '}')) {
                if (t->len >= 0 && i >= t->len) ERR("too many values for this array");
                init_runtime(p, t->base, off + i * t->base->size);
                i++;
                if (!accept(p, ',')) { expect(p, '}'); break; }
            }
        } else if (t->kind == TY_STRUCT) {
            int i = 0;
            while (!accept(p, '}')) {
                if (i >= t->st->nfields) ERR("too many values for %s", t->st->name);
                Field *f = &t->st->fields[i];
                init_runtime(p, f->type, off + f->offset);
                i++;
                if (!accept(p, ',')) { expect(p, '}'); break; }
            }
        } else {
            init_runtime(p, t, off);
            expect(p, '}');
        }
        return;
    }
    if (t->kind == TY_ARRAY && t->base->kind == TY_INT && t->base->size == 1 && at->kind == TK_STR) {
        int len;
        char *s = string_lit(p, &len);
        if (t->len >= 0 && len + 1 > t->len) error_at(p, at, "the string is longer than the array");
        EMIT(0x48, 0x8B, 0x3C, 0x24);                        // mov rdi, [rsp]
        if (off) { EMIT(0x48, 0x81, 0xC7); e32(p, (u32)off); }   // add rdi, off
        mov_rax64(p, (u64)s);
        EMIT(0x48, 0x89, 0xC6);                              // mov rsi, rax
        eb(p, 0xB9); e32(p, (u32)(len + 1));
        EMIT(0xF3, 0xA4);
        return;
    }
    if (t->kind == TY_ARRAY) error_at(p, at, "use { ... } to fill an array");
    addr_push(p, off);
    V v = expr_assign(p);
    if (t->kind == TY_STRUCT) {
        if (v.t->kind != TY_STRUCT || v.t->st != t->st || !v.lv) error_at(p, at, "expected a %s", t->st->name);
    } else {
        v = rval(p, v);
        convert(p, v.t, t, at);
    }
    pop_rcx(p);
    store(p, t);
}

static void write_const(u8 *dst, Type *t, CV c) {
    if (t->kind == TY_FLOAT) {
        double d = cv_f(c);
        memcpy(dst, &d, 8);
        return;
    }
    i64 v = c.f ? (i64)c.d : c.i;
    memcpy(dst, &v, t->size > 8 ? 8 : t->size);
}

// global initializers: constants are written now, anything else becomes code
static void init_global(P *p, Type *t, u8 *addr) {
    Token *at = cur(p);
    if (is_op(at, '{')) {
        p->p++;
        if (t->kind == TY_ARRAY) {
            int i = 0;
            while (!accept(p, '}')) {
                if (i >= t->len) ERR("too many values for this array");
                init_global(p, t->base, addr + i * t->base->size);
                i++;
                if (!accept(p, ',')) { expect(p, '}'); break; }
            }
        } else if (t->kind == TY_STRUCT) {
            int i = 0;
            while (!accept(p, '}')) {
                if (i >= t->st->nfields) ERR("too many values for %s", t->st->name);
                Field *f = &t->st->fields[i];
                init_global(p, f->type, addr + f->offset);
                i++;
                if (!accept(p, ',')) { expect(p, '}'); break; }
            }
        } else {
            init_global(p, t, addr);
            expect(p, '}');
        }
        return;
    }
    if (t->kind == TY_ARRAY && t->base->kind == TY_INT && t->base->size == 1 && at->kind == TK_STR) {
        int len;
        char *s = string_lit(p, &len);
        if (len + 1 > t->len) error_at(p, at, "the string is longer than the array");
        memcpy(addr, s, len + 1);
        return;
    }
    if (t->kind == TY_ARRAY) error_at(p, at, "use { ... } to fill an array");
    if (is_scalar(t)) {
        CV c;
        if (try_const(p, &c)) {
            if (t->kind == TY_PTR && (c.f || c.i)) error_at(p, at, "a pointer cannot be set to a number");
            write_const(addr, t, c);
            return;
        }
    }
    mov_rax64(p, (u64)addr);
    push_rax(p);
    V v = expr_assign(p);
    if (t->kind == TY_STRUCT) {
        if (v.t->kind != TY_STRUCT || v.t->st != t->st || !v.lv) error_at(p, at, "expected a %s", t->st->name);
    } else {
        v = rval(p, v);
        convert(p, v.t, t, at);
    }
    pop_rcx(p);
    store(p, t);
}

static void function_def(P *p, Type *ret, Token *name);
static void function_def_ex(P *p, Type *ret, Type *cls, Token *name, bool dtor);

static Sym *ctor_of(P *p, Type *t) {
    if (p->lang != 2 || t->kind != TY_STRUCT) return NULL;
    return find_method(p, t, t->st->name, (int)strlen(t->st->name));
}

// "auto x = expr;"
static void auto_decl(P *p, Token *nt) {
    if (!accept(p, '=')) error_at(p, nt, "auto needs a value to take its type from");
    bool global = !p->in_func && p->scope == 0;
    if (global) {
        // the value is computed now, at run time of the top-level code
        Token *at = cur(p);
        V v = rval(p, expr_assign(p));
        if (v.t->kind == TY_VOID) error_at(p, at, "this has no value");
        u8 *mem = ctx_alloc(p->ctx, 8);
        Sym *y = ctx_add(p->ctx, nt->s, nt->len, S_GLOBAL);
        y->type = v.t;
        y->val = (i64)mem;
        EMIT(0x48, 0xB9); e64(p, (u64)mem);              // mov rcx, mem
        store(p, v.t);
        return;
    }
    Token *at = cur(p);
    V v = rval(p, expr_assign(p));
    if (v.t->kind == TY_VOID) error_at(p, at, "this has no value");
    int off = alloc_local(p, v.t);
    EMIT(0x48, 0x8D, 0x8D); e32(p, (u32)off);           // lea rcx, [rbp + off]
    store(p, v.t);
    add_local(p, nt, v.t, off);
}

// after the base type: one or more declarators
static void declaration(P *p, Type *bt, bool is_const) {
    bool is_static = p->saw_static;
    for (;;) {
        Type *t = pointers(p, bt);
        bool is_ref = p->lang == 2 && (accept(p, '&') || accept(p, OP2('&', '&')));
        Token *nt = cur(p);
        if (nt->kind != TK_ID) ERR("expected a name");
        if (clay_builtin_kind(nt->s, nt->len) == 1) ERR("'%.*s' is a keyword", nt->len, nt->s);
        p->p++;
        if (p->lang == 2 && accept(p, OP2(':', ':'))) {
            // int Class::method(...) { ... }
            Sym *cy = ctx_find(p->ctx, nt->s, nt->len);
            if (!cy || cy->kind != S_TYPE || cy->type->kind != TY_STRUCT) error_at(p, nt, "'%.*s' is not a class", nt->len, nt->s);
            bool dtor = accept(p, '~');
            Token *mn = cur(p);
            if (mn->kind != TK_ID) ERR("expected a method name");
            p->p++;
            function_def_ex(p, t, cy->type, mn, dtor);
            return;
        }
        if (bt == &T_auto) {
            auto_decl(p, nt);
            if (!accept(p, ',')) break;
            continue;
        }
        bool ctor_args = false;
        if (is_op(cur(p), '(')) {
            // C++ "Point p(1, 2);" constructs an object; otherwise this is a function
            bool obj = p->lang == 2 && t->kind == TY_STRUCT && ctor_of(p, t) &&
                       (p->in_func || p->scope > 0 || !(peek(p, 1)->kind == TK_ID && (p->p++, is_type_start(p) ? (p->p--, 1) : (p->p--, 0))) || is_op(peek(p, 1), ')'));
            if (!obj) {
                if (p->in_func || p->scope > 0) error_at(p, nt, "functions cannot be defined inside other code");
                function_def(p, t, nt);
                return;
            }
            ctor_args = true;
        }
        if (is_ref) {
            // a local reference: holds the address of what it refers to
            if (!accept(p, '=')) error_at(p, nt, "a reference needs something to refer to");
            Token *at = cur(p);
            V v = expr_assign(p);
            if (!v.lv) error_at(p, at, "a reference needs a variable");
            Type *pt = ptr_to(p, t);
            int off = alloc_local(p, pt);
            EMIT(0x48, 0x8D, 0x8D); e32(p, (u32)off);       // lea rcx, [rbp + off]
            EMIT(0x48, 0x89, 0x01);                          // mov [rcx], rax
            Sym *s = add_local(p, nt, pt, off);
            s->ref = true;
            if (!accept(p, ',')) break;
            continue;
        }
        t = declarator_dims(p, t);
        if (t->kind == TY_VOID) error_at(p, nt, "a variable cannot be void");
        if (t->kind == TY_STRUCT && !t->st->complete) error_at(p, nt, "%s is not defined yet", t->st->name);
        bool has_init = is_op(cur(p), '=');
        if (t->kind == TY_ARRAY && t->len < 0) {
            if (!has_init) error_at(p, nt, "an array needs a size");
            Token *it = peek(p, 1);
            int n;
            if (it->kind == TK_STR) {
                n = 0;
                for (int k = 1; peek(p, k)->kind == TK_STR; k++) n += peek(p, k)->slen;
                n++;
            } else if (is_op(it, '{')) {
                p->p++;
                n = count_init(p);
                p->p--;
            } else {
                error_at(p, it, "use { ... } to fill an array");
            }
            t = array_of(p, t->base, n);
        }
        bool global = !p->in_func && p->scope == 0;
        if (is_static && !global) {
            // a C static local lives in global memory, but its name is local
            u8 *mem = ctx_alloc(p->ctx, MAX(t->size, 8));
            if (accept(p, '=')) init_global(p, t, mem);
            Sym *s = add_local(p, nt, t, 0);
            s->is_static = true;
            s->val = (i64)mem;
            if (!accept(p, ',')) break;
            continue;
        }
        if (is_const && has_init && is_scalar(t) && global) {
            p->p++;
            CV c;
            if (try_const(p, &c)) {
                Sym *y = ctx_add(p->ctx, nt->s, nt->len, S_CONST);
                y->type = t->kind == TY_FLOAT ? &T_float : &T_int;
                y->val = t->kind == TY_FLOAT ? f_to_bits(cv_f(c)) : (c.f ? (i64)c.d : c.i);
                if (!accept(p, ',')) break;
                continue;
            }
            p->p--;
        }
        if (global) {
            u8 *mem = ctx_alloc(p->ctx, MAX(t->size, 8));
            Sym *y = ctx_add(p->ctx, nt->s, nt->len, S_GLOBAL);
            y->type = t;
            y->val = (i64)mem;
            if (accept(p, '=')) init_global(p, t, mem);
            Sym *ctor = ctor_of(p, t);
            if (ctor) {
                mov_rax64(p, (u64)mem);
                bool parens = ctor_args && accept(p, '(');
                call_func(p, ctor->fn, nt, parens, true);
            }
        } else {
            int off = alloc_local(p, t);
            if (t->kind == TY_STRUCT || t->kind == TY_ARRAY) zero_local(p, off, t->size);
            else {
                EMIT(0x31, 0xC0);
                EMIT(0x48, 0x8D, 0x8D); e32(p, (u32)off);     // lea rcx, [rbp + off]
                EMIT(0x48, 0x89, 0x01);                        // mov [rcx], rax
            }
            if (accept(p, '=')) {
                EMIT(0x48, 0x8D, 0x85); e32(p, (u32)off);     // lea rax, [rbp + off]
                push_rax(p);
                init_runtime(p, t, 0);
                pop_rax(p);
            }
            Sym *ctor = ctor_of(p, t);
            if (ctor) {
                EMIT(0x48, 0x8D, 0x85); e32(p, (u32)off);     // lea rax, [rbp + off]
                bool parens = ctor_args && accept(p, '(');
                call_func(p, ctor->fn, nt, parens, true);
            }
            add_local(p, nt, t, off);
        }
        if (!accept(p, ',')) break;
    }
    expect(p, ';');
}

// ================================================================ functions

static void prologue(P *p, int *frame_at) {
    eb(p, 0x55);                                             // push rbp
    EMIT(0x48, 0x89, 0xE5);                                  // mov rbp, rsp
    EMIT(0x48, 0x81, 0xEC);                                  // sub rsp, frame
    *frame_at = here(p);
    e32(p, 0);
    mov_rax64(p, (u64)&g_stack_limit);
    EMIT(0x48, 0x3B, 0x20);                                  // cmp rsp, [rax]
    EMIT(0x73, 12);                                          // jae +12
    mov_rax64(p, (u64)clay_overflow_stub);
    EMIT(0xFF, 0xD0);
}

static void epilogue(P *p) {
    EMIT(0xC9, 0xC3);                                        // leave; ret
}

static void *finish_code(P *p) {
    u8 *code = ctx_alloc(p->ctx, p->e->len);
    memcpy(code, p->e->buf, p->e->len);
    return code;
}

static void block(P *p);

static void function_def(P *p, Type *ret, Token *name) {
    function_def_ex(p, ret, NULL, name, false);
}

// compiles a method written inside a class body (called after the class is complete)
static void compile_method(P *p, Type *cls) {
    while (accept_id(p, "virtual") || accept_id(p, "static") || accept_id(p, "inline") || accept_id(p, "explicit")) {}
    if (accept(p, '~')) {
        Token *n = cur(p);
        p->p++;
        function_def_ex(p, &T_void, cls, n, true);
        return;
    }
    Token *t = cur(p);
    if (t->kind == TK_ID && (int)strlen(cls->st->name) == t->len && !strncmp(t->s, cls->st->name, t->len) && is_op(peek(p, 1), '(')) {
        p->p++;
        function_def_ex(p, &T_void, cls, t, false);
        return;
    }
    Type *ret = pointers(p, base_type(p));
    if (accept(p, '&')) ret = ptr_to(p, ret);
    Token *n = cur(p);
    if (is_id(n, "operator")) ERR("operator overloading is not supported");
    if (n->kind != TK_ID) ERR("expected a method name");
    p->p++;
    function_def_ex(p, ret, cls, n, false);
}

static void function_def_ex(P *p, Type *ret, Type *cls, Token *name, bool dtor) {
    if (ret->kind == TY_STRUCT) error_at(p, name, "functions cannot return a struct (return a pointer)");
    if (ret->kind == TY_ARRAY) error_at(p, name, "functions cannot return an array");
    expect(p, '(');
    FuncInfo fi;
    memset(&fi, 0, sizeof fi);
    char full[112];
    if (cls) snprintf(full, sizeof full, "%s::%s%.*s", cls->st->name, dtor ? "~" : "", name->len, name->s);
    else name_of(name, full, sizeof full);
    strlcpy(fi.name, full, sizeof fi.name);
    fi.ret = ret;
    Token *pnames[16];
    static Token this_tok, anon_tok;
    this_tok = *name;
    this_tok.kind = TK_ID;
    this_tok.s = "this";
    this_tok.len = 4;
    anon_tok = this_tok;
    anon_tok.s = "<unnamed>";
    anon_tok.len = 9;
    if (cls) {
        fi.pt[0] = ptr_to(p, cls);
        pnames[0] = &this_tok;
        fi.np = 1;
    }
    if (!accept(p, ')')) {
        if (is_id(cur(p), "void") && is_op(peek(p, 1), ')')) {
            p->p += 2;
        } else {
            for (;;) {
                if (fi.np == 16) ERR("too many parameters (16 at most)");
                if (accept(p, OP3('.', '.', '.'))) {
                    fi.variadic = true;
                    expect(p, ')');
                    break;
                }
                Type *pt = pointers(p, base_type(p));
                if (p->lang == 2 && (accept(p, '&') || accept(p, OP2('&', '&')))) {
                    fi.is_ref[fi.np] = true;
                    pt = ptr_to(p, pt);
                }
                Token *pn = cur(p);
                if (pn->kind != TK_ID) pn = &anon_tok;        // prototypes may leave names out
                else p->p++;
                if (accept(p, '[')) {
                    while (!accept(p, ']')) p->p++;
                    pt = ptr_to(p, pt);
                }
                if (pt->kind == TY_STRUCT) error_at(p, pn, p->lang == 2 ? "pass objects by reference (%s &%.*s) or pointer" : "pass structs by pointer (%s *%.*s)", pt->st->name, pn->len, pn->s);
                if (pt->kind == TY_VOID) error_at(p, pn, "a parameter cannot be void");
                if (accept(p, '=')) {
                    CV c;
                    Token *at = cur(p);
                    fi.hasdef[fi.np] = true;
                    if (at->kind == TK_STR) {
                        fi.defv[fi.np] = (i64)string_lit(p, NULL);
                    } else {
                        if (!try_const(p, &c)) error_at(p, at, "a default value must be a constant");
                        fi.defv[fi.np] = pt->kind == TY_FLOAT ? f_to_bits(cv_f(c)) : (c.f ? (i64)c.d : c.i);
                    }
                } else if (fi.np && fi.hasdef[fi.np - 1]) {
                    error_at(p, pn, "parameters after one with a default need defaults too");
                }
                fi.pt[fi.np] = pt;
                pnames[fi.np] = pn;
                fi.np++;
                if (accept(p, ')')) break;
                expect(p, ',');
            }
        }
    }
    while (accept_id(p, "const") || accept_id(p, "override") || accept_id(p, "noexcept") || accept_id(p, "final")) {}
    if (accept(p, '=')) {                    // "= 0", "= default", "= delete"
        p->p++;
        expect(p, ';');
        return;
    }
    // a prototype of a built-in (from code written without #include): nothing to do
    if (!cls && is_op(cur(p), ';') && find_builtin(full, (int)strlen(full))) {
        p->p++;
        return;
    }
    int flen = (int)strlen(full);
    Sym *y = ctx_find(p->ctx, full, flen);
    FuncInfo *f;
    if (y && y->kind == S_FUNC) {
        f = y->fn;
    } else {
        y = ctx_add(p->ctx, full, flen, S_FUNC);
        f = ctx_alloc(p->ctx, sizeof *f);
        f->slot = ctx_alloc(p->ctx, 8);
        *f->slot = (u64)clay_undef_stub;
        y->fn = f;
    }
    u64 *slot = f->slot;
    bool was_defined = f->defined;
    int was_len = f->code_len;
    *f = fi;
    f->slot = slot;
    f->defined = was_defined;
    f->code_len = was_len;
    y->type = ret;
    if (accept(p, ';')) return;          // prototype
    if (!is_op(cur(p), '{') && !(cls && is_op(cur(p), ':'))) ERR("expected '{' or ';' after the function header");
    if (fi.variadic) error_at(p, name, "functions with ... are not supported (only built-ins like printf take them)");
    Type *saved_class = p->cur_class;
    p->cur_class = cls;

    // save the state of whatever we were compiling (the top-level code)
    Emit *saved_e = p->e;
    Local *saved_locals = p->locals;
    int saved_n = p->nlocals, saved_cap = p->caplocals, saved_scope = p->scope, saved_frame = p->frame;
    Type *saved_ret = p->ret_type;
    Loop *saved_loop = p->loop;
    Emit fe = { NULL, 0, 0 };
    p->e = &fe;
    p->locals = NULL;
    p->nlocals = p->caplocals = 0;
    p->scope = 1;
    p->frame = 0;
    p->ret_type = ret;
    p->in_func = true;
    p->loop = NULL;

    int frame_at;
    prologue(p, &frame_at);
    for (int i = 0; i < fi.np; i++) {
        Sym *s = add_local(p, pnames[i], fi.pt[i], 16 + 8 * (fi.np - 1 - i));
        s->ref = fi.is_ref[i];
    }
    if (cls && accept(p, ':')) {
        // constructor initializer list: x(a), y(b)
        for (;;) {
            Token *fnm = cur(p);
            Field *fld = fnm->kind == TK_ID ? find_field(cls->st, fnm) : NULL;
            if (!fld) error_at(p, fnm, "%s has no field '%.*s'", cls->st->name, fnm->len, fnm->s);
            p->p++;
            expect(p, '(');
            load_this(p);
            if (fld->offset) { EMIT(0x48, 0x05); e32(p, (u32)fld->offset); }
            push_rax(p);
            Token *at = cur(p);
            V v = rval(p, expr_assign(p));
            convert(p, v.t, fld->type, at);
            pop_rcx(p);
            store(p, fld->type);
            expect(p, ')');
            if (!accept(p, ',')) break;
        }
    }
    block(p);
    EMIT(0x31, 0xC0);                                        // fall off the end: return 0
    epilogue(p);
    patch32(p, frame_at, (u32)((p->frame + 15) & ~15));
    void *code = finish_code(p);
    f->code_len = fe.len;
    kfree(fe.buf);
    *f->slot = (u64)code;
    f->defined = true;

    p->e = saved_e;
    p->locals = saved_locals;
    p->nlocals = saved_n;
    p->caplocals = saved_cap;
    p->scope = saved_scope;
    p->frame = saved_frame;
    p->ret_type = saved_ret;
    p->in_func = false;
    p->loop = saved_loop;
    p->cur_class = saved_class;
}

// ================================================================ statements

static void loop_push(P *p, Loop *l, bool sw) {
    memset(l, 0, sizeof *l);
    l->is_switch = sw;
    l->up = p->loop;
    p->loop = l;
}

static void list_add(P *p, int **arr, int *n, int *cap, int v) {
    if (*n == *cap) {
        int nc = *cap ? *cap * 2 : 8;
        int *na = tmp_alloc(p, sizeof(int) * nc);
        if (*arr) memcpy(na, *arr, sizeof(int) * *n);
        *arr = na;
        *cap = nc;
    }
    (*arr)[(*n)++] = v;
}

static void loop_pop(P *p, int cont_target) {
    Loop *l = p->loop;
    for (int i = 0; i < l->nbrk; i++) patch_here(p, l->brk[i]);
    for (int i = 0; i < l->ncont; i++) patch_to(p, l->cont[i], cont_target);
    p->loop = l->up;
}

static void block(P *p) {
    expect(p, '{');
    scope_open(p);
    while (!accept(p, '}')) {
        if (cur(p)->kind == TK_EOF) ERR("missing '}'");
        statement(p);
    }
    scope_close(p);
}

static void print_statement(P *p) {
    // "format", args;  ->  Print("format", args);
    const Builtin *b = find_builtin("Print", 5);
    char *s = string_lit(p, NULL);
    mov_rax64(p, (u64)s);
    push_rax(p);
    int n = 1;
    while (accept(p, ',')) {
        Token *at = cur(p);
        V v = rval(p, expr_assign(p));
        if (v.t->kind == TY_VOID) error_at(p, at, "this has no value");
        push_rax(p);
        n++;
    }
    expect(p, ';');
    EMIT(0x48, 0x89, 0xE1);
    eb(p, 0xBA); e32(p, (u32)n);
    EMIT(0x48, 0x89, 0xE3);
    EMIT(0x48, 0x83, 0xE4, 0xF0);
    EMIT(0x48, 0x83, 0xEC, 0x20);
    mov_rax64(p, (u64)b->fn);
    EMIT(0xFF, 0xD0);
    EMIT(0x48, 0x89, 0xDC);
    EMIT(0x48, 0x81, 0xC4); e32(p, (u32)(n * 8));
}

static void directive(P *p) {
    Token *t = cur(p);
    if (accept_id(p, "include")) {
        Token *f = cur(p);
        if (f->kind != TK_STR) ERR("#include needs a file name in quotes");
        p->p++;
        char path[256];
        // relative to the including file first
        const char *slash = strrchr(p->file, '/');
        bool found = false;
        if (f->str[0] != '/' && slash) {
            snprintf(path, sizeof path, "%.*s/%s", (int)(slash - p->file), p->file, f->str);
            FsNode *n = fs_lookup(g_cur->cwd, path);
            found = n && !n->dir;
        }
        if (!found) strlcpy(path, f->str, sizeof path);
        if (p->ctx->depth > 8) error_at(p, f, "#include goes too deep");
        char err[256];
        p->ctx->depth++;
        bool ok = clay_run_file(p->ctx, path, err, sizeof err);
        p->ctx->depth--;
        if (!ok) error_at(p, f, "%s", err);
        accept(p, ';');
        return;
    }
    if (accept_id(p, "define")) {
        Token *nt = cur(p);
        if (nt->kind != TK_ID) ERR("#define needs a name");
        p->p++;
        // the value must be on the same line
        Token *v = cur(p);
        if (v->line != nt->line) error_at(p, nt, "#define needs a value");
        if (v->kind == TK_STR) {
            char *s = string_lit(p, NULL);
            Sym *y = ctx_add(p->ctx, nt->s, nt->len, S_CONST);
            y->type = ptr_to(p, &T_u8);
            y->val = (i64)s;
        } else {
            CV c;
            if (!try_const(p, &c)) {
                // allow a trailing token on the next line
                int save = p->p;
                CV c2 = cx_ternary(p);
                if (!c2.ok) error_at(p, v, "#define only supports numbers and strings");
                c = c2;
                (void)save;
            }
            Sym *y = ctx_add(p->ctx, nt->s, nt->len, S_CONST);
            y->type = c.f ? &T_float : &T_int;
            y->val = c.f ? f_to_bits(c.d) : c.i;
        }
        accept(p, ';');
        return;
    }
    error_at(p, t, "unknown directive (use #include or #define)");
}

static void asm_block(P *p, Token *at);

// ---- assembly support: built-ins called from asm go through a small trampoline
// that moves rdi, rsi, rdx, rcx, r8, r9 into the (args, n) form built-ins take.
static u64 make_thunk(const Builtin *b) {
    int n = 0;
    bool variadic = false;
    for (const char *q = b->params; *q; q++) {
        if (*q == '.') variadic = true;
        else if (*q != '|') n++;
    }
    if (variadic || n > 6) n = 6;
    u8 *t = kmalloc(96);
    int k = 0;
    t[k++] = 0x55;                                        // push rbp
    t[k++] = 0x48; t[k++] = 0x89; t[k++] = 0xE5;          // mov rbp, rsp
    static const u8 pushes[6][2] = { { 0x57 }, { 0x56 }, { 0x52 }, { 0x51 }, { 0x41, 0x50 }, { 0x41, 0x51 } };
    static const int plen[6] = { 1, 1, 1, 1, 2, 2 };
    for (int i = 0; i < n; i++)
        for (int j = 0; j < plen[i]; j++) t[k++] = pushes[i][j];
    t[k++] = 0x48; t[k++] = 0x89; t[k++] = 0xE1;          // mov rcx, rsp
    t[k++] = 0xBA; t[k++] = (u8)n; t[k++] = 0; t[k++] = 0; t[k++] = 0;
    t[k++] = 0x48; t[k++] = 0x83; t[k++] = 0xE4; t[k++] = 0xF0;
    t[k++] = 0x48; t[k++] = 0x83; t[k++] = 0xEC; t[k++] = 0x20;
    t[k++] = 0x48; t[k++] = 0xB8;
    u64 fn = (u64)b->fn;
    for (int i = 0; i < 8; i++) t[k++] = (u8)(fn >> (8 * i));
    t[k++] = 0xFF; t[k++] = 0xD0;                          // call rax
    t[k++] = 0x48; t[k++] = 0x89; t[k++] = 0xEC;          // mov rsp, rbp
    t[k++] = 0x5D;                                         // pop rbp
    t[k++] = 0xC3;
    u64 *cell = (u64 *)(t + 80);
    *cell = (u64)t;
    return (u64)cell;
}

typedef struct {
    ClayCtx *ctx;
    struct { const Builtin *b; u64 cell; } thunks[64];
    int nthunks;
} AsmUser;

static int asm_resolve(void *user, const char *name, u64 *value) {
    AsmUser *u = user;
    int len = (int)strlen(name);
    if (u->ctx) {
        Sym *y = ctx_find(u->ctx, name, len);
        if (y && y->kind == S_GLOBAL) { *value = (u64)y->val; return 1; }
        if (y && y->kind == S_FUNC) { *value = (u64)y->fn->slot; return 2; }
        if (y && y->kind == S_CONST) { *value = (u64)y->val; return 3; }
    }
    const Builtin *b = find_builtin(name, len);
    if (b) {
        for (int i = 0; i < u->nthunks; i++)
            if (u->thunks[i].b == b) { *value = u->thunks[i].cell; return 2; }
        if (u->nthunks < 64) {
            u->thunks[u->nthunks].b = b;
            u->thunks[u->nthunks].cell = make_thunk(b);
            *value = u->thunks[u->nthunks++].cell;
            return 2;
        }
    }
    const BiConst *c = find_const(name, len);
    if (c && !c->isf) { *value = (u64)c->i; return 3; }
    return 0;
}

// asm { ... } inside Clay / C code: assembled and placed inline
static void asm_block(P *p, Token *at) {
    Token *open = cur(p);
    expect(p, '{');
    int depth = 1, i = p->p;
    for (; i < p->ntk && p->tk[i].kind != TK_EOF; i++) {
        if (is_op(&p->tk[i], '{')) depth++;
        if (is_op(&p->tk[i], '}') && --depth == 0) break;
    }
    if (depth) error_at(p, at, "missing '}' after asm");
    Token *close = &p->tk[i];
    const char *text = open->s + 1;
    int len = (int)(close->s - text);
    AsmUser *u = tmp_alloc(p, sizeof *u);
    u->ctx = p->ctx;
    AsmEnv env = { u, asm_resolve, 0 };
    u8 *code;
    char err[200];
    int n = asm_assemble(text, len, p->file, open->line - 1, &env, &code, err, sizeof err);
    if (n < 0) {
        strlcpy(p->err, err, p->errcap);
        k_longjmp(p->jb, 1);
    }
    for (int k = 0; k < n; k++) eb(p, code[k]);
    kfree(code);
    p->p = i + 1;
}

// runs a whole .asm file: entry at main (or _start, or the top); ends with ret
static bool asm_run(const char *src, int len, const char *file, bool run, char *err, usize errcap) {
    AsmUser *u = kcalloc(sizeof *u);
    AsmEnv env = { u, asm_resolve, 0 };
    u8 *code;
    int n = asm_assemble(src, len, file, 0, &env, &code, err, (int)errcap);
    if (n < 0) {
        kfree(u);
        return false;
    }
    if (!run) {
        kfree(code);
        kfree(u);
        return true;
    }
    // copy the code and add a wrapper that restores the stack whatever the program does
    int w = (n + 15) & ~15;
    u8 *m = kcalloc(w + 64);
    memcpy(m, code, n);
    kfree(code);
    u8 *q = m + w;
    int save = w + 24;
    i32 r;
    q[0] = 0x48; q[1] = 0x89; q[2] = 0x25; r = save - (w + 7); memcpy(q + 3, &r, 4);     // mov [rip+save], rsp
    q[7] = 0xE8; r = env.entry - (w + 12); memcpy(q + 8, &r, 4);                         // call entry
    q[12] = 0x48; q[13] = 0x8B; q[14] = 0x25; r = save - (w + 19); memcpy(q + 15, &r, 4); // mov rsp, [rip+save]
    q[19] = 0xC3;
    clay_call(m + w, NULL, 0);
    return true;
}

// C++ "cout << a << b << endl;" and "cin >> a >> b;"
static void stream_statement(P *p, bool out) {
    if (out) {
        while (accept(p, OP2('<', '<'))) {
            if (accept_id(p, "endl")) {
                mov_rax(p, '\n');
                push_rax(p);
                bicall(p, "__out_char", 1);
                continue;
            }
            Token *at = cur(p);
            V v = rval(p, binary(p, 9));
            push_rax(p);
            Type *t = v.t;
            if (t->kind == TY_FLOAT) bicall(p, "__out_float", 1);
            else if (t->is_str || (t->kind == TY_PTR && t->base->kind == TY_INT && t->base->size == 1)) bicall(p, "__out_str", 1);
            else if (t->kind == TY_INT && t->size == 1 && t != &T_bool) bicall(p, "__out_char", 1);
            else if (t->kind == TY_PTR) bicall(p, "__out_ptr", 1);
            else if (t->kind == TY_INT || t->kind == TY_PTR) bicall(p, t->uns && t->size == 8 ? "__out_uint" : "__out_int", 1);
            else error_at(p, at, "cannot print this with cout");
        }
    } else {
        while (accept(p, OP2('>', '>'))) {
            Token *at = cur(p);
            V v = unary(p);
            Type *t = v.t;
            if (t->kind == TY_ARRAY && t->base->size == 1) {
                push_rax(p);
                bicall(p, "__cin_into", 1);
                continue;
            }
            if (!v.lv) error_at(p, at, "cin needs a variable");
            push_rax(p);
            if (t->kind == TY_FLOAT) bicall(p, "__cin_float", 0);
            else if (t->is_str || (t->kind == TY_PTR && t->base->size == 1)) bicall(p, "__cin_word", 0);
            else if (t->kind == TY_INT && t->size == 1 && t != &T_bool) bicall(p, "__cin_char", 0);
            else if (t->kind == TY_INT) bicall(p, "__cin_int", 0);
            else error_at(p, at, "cannot read this with cin");
            pop_rcx(p);
            store(p, t);
        }
    }
    expect(p, ';');
}

static void typedef_statement(P *p) {
    Type *bt = base_type(p);
    for (;;) {
        Type *t = pointers(p, bt);
        if (is_op(cur(p), '(')) ERR("function pointer typedefs are not supported");
        Token *nt = cur(p);
        if (nt->kind != TK_ID) ERR("expected a name for the typedef");
        p->p++;
        t = declarator_dims(p, t);
        Sym *y = ctx_add(p->ctx, nt->s, nt->len, S_TYPE);
        y->type = t;
        if (!accept(p, ',')) break;
    }
    expect(p, ';');
}

static void statement(P *p) {
    Token *t = cur(p);
    if (is_op(t, ';')) { p->p++; return; }
    if (t->kind == TK_ID && p->lang) {
        if (is_id(t, "typedef")) { p->p++; typedef_statement(p); return; }
        if (is_id(t, "template")) ERR("templates are not supported");
        if (p->lang == 2) {
            if (is_id(t, "using")) {
                while (cur(p)->kind != TK_EOF && !accept(p, ';')) p->p++;
                return;
            }
            if (is_id(t, "namespace")) {
                p->p++;
                if (cur(p)->kind == TK_ID) p->p++;
                expect(p, '{');
                while (!accept(p, '}')) {
                    if (cur(p)->kind == TK_EOF) ERR("missing '}' at the end of the namespace");
                    statement(p);
                }
                return;
            }
            if ((is_id(t, "cout") || is_id(t, "cerr")) && is_op(peek(p, 1), OP2('<', '<'))) {
                p->p++;
                stream_statement(p, true);
                p->last_expr = false;
                return;
            }
            if (is_id(t, "cin") && is_op(peek(p, 1), OP2('>', '>'))) {
                p->p++;
                stream_statement(p, false);
                p->last_expr = false;
                return;
            }
            // Class::Class(...) and Class::~Class() written outside the class
            Sym *cy = ctx_find(p->ctx, t->s, t->len);
            if (cy && cy->kind == S_TYPE && cy->type->kind == TY_STRUCT && is_op(peek(p, 1), OP2(':', ':'))) {
                p->p += 2;
                bool dtor = accept(p, '~');
                Token *mn = cur(p);
                p->p++;
                function_def_ex(p, &T_void, cy->type, mn, dtor);
                return;
            }
        }
    }
    if (is_id(t, "asm") && is_op(peek(p, 1), '{')) { p->p++; asm_block(p, t); return; }
    if (is_op(t, '{')) { block(p); return; }
    if (is_op(t, '#')) { p->p++; directive(p); return; }
    if (t->kind == TK_STR && (is_op(peek(p, 1), ',') || is_op(peek(p, 1), ';') || peek(p, 1)->kind == TK_STR)) {
        print_statement(p);
        p->last_expr = false;
        return;
    }
    if (t->kind == TK_ID) {
        if (is_id(t, "if")) {
            p->p++;
            expect(p, '(');
            Token *at = cur(p);
            cond(p, expr(p), at);
            expect(p, ')');
            int jelse = jz_fwd(p);
            statement(p);
            if (accept_id(p, "else")) {
                int jend = jmp_fwd(p);
                patch_here(p, jelse);
                statement(p);
                patch_here(p, jend);
            } else {
                patch_here(p, jelse);
            }
            p->last_expr = false;
            return;
        }
        if (is_id(t, "while")) {
            p->p++;
            expect(p, '(');
            int top = here(p);
            Token *at = cur(p);
            cond(p, expr(p), at);
            expect(p, ')');
            int jend = jz_fwd(p);
            Loop l;
            loop_push(p, &l, false);
            statement(p);
            int cont = here(p);
            emit_tick(p);
            jmp_back(p, top);
            patch_here(p, jend);
            loop_pop(p, cont);
            p->last_expr = false;
            return;
        }
        if (is_id(t, "do")) {
            p->p++;
            int top = here(p);
            Loop l;
            loop_push(p, &l, false);
            statement(p);
            int cont = here(p);
            emit_tick(p);
            if (!accept_id(p, "while")) ERR("expected 'while' after the do block");
            expect(p, '(');
            Token *at = cur(p);
            cond(p, expr(p), at);
            expect(p, ')');
            accept(p, ';');
            int j = jnz_fwd(p);
            patch_to(p, j, top);
            loop_pop(p, cont);
            p->last_expr = false;
            return;
        }
        if (is_id(t, "for")) {
            p->p++;
            expect(p, '(');
            scope_open(p);
            if (!accept(p, ';')) {
                if (is_type_start(p)) {
                    bool c = is_id(cur(p), "const");
                    declaration(p, base_type(p), c);
                } else {
                    expr(p);
                    expect(p, ';');
                }
            }
            int top = here(p);
            int jend = -1;
            if (!accept(p, ';')) {
                Token *at = cur(p);
                cond(p, expr(p), at);
                expect(p, ';');
                jend = jz_fwd(p);
            }
            int jbody = jmp_fwd(p);
            int inc = here(p);
            if (!is_op(cur(p), ')')) expr(p);
            expect(p, ')');
            jmp_back(p, top);
            patch_here(p, jbody);
            Loop l;
            loop_push(p, &l, false);
            statement(p);
            int cont = here(p);
            emit_tick(p);
            jmp_back(p, inc);
            if (jend >= 0) patch_here(p, jend);
            loop_pop(p, cont);
            scope_close(p);
            p->last_expr = false;
            return;
        }
        if (is_id(t, "switch")) {
            p->p++;
            expect(p, '(');
            Token *at = cur(p);
            V v = rval(p, expr(p));
            if (v.t->kind != TY_INT) error_at(p, at, "switch needs an integer");
            expect(p, ')');
            int tmp = alloc_local(p, &T_int);
            EMIT(0x48, 0x89, 0x85); e32(p, (u32)tmp);        // mov [rbp + tmp], rax
            int jdisp = jmp_fwd(p);
            Loop l;
            loop_push(p, &l, true);
            i64 *vals = NULL;
            int *poss = NULL, nc = 0, capc = 0, defpos = -1;
            expect(p, '{');
            scope_open(p);
            while (!accept(p, '}')) {
                if (cur(p)->kind == TK_EOF) ERR("missing '}'");
                if (accept_id(p, "case")) {
                    i64 cv = const_int(p, "a case value");
                    expect(p, ':');
                    if (nc == capc) {
                        int ncap = capc ? capc * 2 : 16;
                        i64 *nv = tmp_alloc(p, sizeof(i64) * ncap);
                        int *np = tmp_alloc(p, sizeof(int) * ncap);
                        if (vals) { memcpy(nv, vals, sizeof(i64) * nc); memcpy(np, poss, sizeof(int) * nc); }
                        vals = nv;
                        poss = np;
                        capc = ncap;
                    }
                    for (int i = 0; i < nc; i++) if (vals[i] == cv) ERR("case %lld appears twice", cv);
                    vals[nc] = cv;
                    poss[nc++] = here(p);
                    continue;
                }
                if (accept_id(p, "default")) {
                    expect(p, ':');
                    defpos = here(p);
                    continue;
                }
                statement(p);
            }
            scope_close(p);
            int jout = jmp_fwd(p);
            patch_here(p, jdisp);
            EMIT(0x48, 0x8B, 0x85); e32(p, (u32)tmp);        // mov rax, [rbp + tmp]
            for (int i = 0; i < nc; i++) {
                EMIT(0x48, 0xB9); e64(p, (u64)vals[i]);      // mov rcx, value
                EMIT(0x48, 0x39, 0xC8);                      // cmp rax, rcx
                EMIT(0x0F, 0x84);                            // je case
                int at2 = here(p);
                e32(p, 0);
                patch_to(p, at2, poss[i]);
            }
            if (defpos >= 0) jmp_back(p, defpos);
            patch_here(p, jout);
            Loop *lp = p->loop;
            for (int i = 0; i < lp->nbrk; i++) patch_here(p, lp->brk[i]);
            p->loop = lp->up;
            // continue inside a switch belongs to the enclosing loop
            if (lp->ncont) {
                Loop *outer = p->loop;
                while (outer && outer->is_switch) outer = outer->up;
                if (!outer) ERR("'continue' outside of a loop");
                for (int i = 0; i < lp->ncont; i++) list_add(p, &outer->cont, &outer->ncont, &outer->capcont, lp->cont[i]);
            }
            p->last_expr = false;
            return;
        }
        if (is_id(t, "break")) {
            p->p++;
            if (!p->loop) error_at(p, t, "'break' outside of a loop or switch");
            int j = jmp_fwd(p);
            list_add(p, &p->loop->brk, &p->loop->nbrk, &p->loop->capbrk, j);
            expect(p, ';');
            return;
        }
        if (is_id(t, "continue")) {
            p->p++;
            if (!p->loop) error_at(p, t, "'continue' outside of a loop");
            int j = jmp_fwd(p);
            list_add(p, &p->loop->cont, &p->loop->ncont, &p->loop->capcont, j);
            expect(p, ';');
            return;
        }
        if (is_id(t, "return")) {
            p->p++;
            if (!accept(p, ';')) {
                Token *at = cur(p);
                V v = rval(p, expr(p));
                if (p->ret_type && p->ret_type->kind == TY_VOID) error_at(p, at, "this function returns nothing (void)");
                if (p->ret_type) convert(p, v.t, p->ret_type, at);
                expect(p, ';');
            } else {
                EMIT(0x31, 0xC0);
            }
            epilogue(p);
            return;
        }
        if (is_id(t, "struct") || is_id(t, "class") || is_id(t, "union")) {
            Token *nt = peek(p, 1);
            if (p->lang == 2 && nt->kind == TK_ID && is_op(peek(p, 2), ':') ) ERR("inheritance is not supported");
            if (nt->kind == TK_ID && is_op(peek(p, 2), '{')) {
                p->p += 2;
                Type *st = struct_type(p, nt, true);
                st->st->is_union = is_id(t, "union");
                parse_struct_body(p, st);
                if (accept(p, ';')) return;
                declaration(p, st, false);
                return;
            }
        }
        if (is_id(t, "enum") && (is_op(peek(p, 1), '{') || (peek(p, 1)->kind == TK_ID && is_op(peek(p, 2), '{')))) {
            p->p++;
            if (cur(p)->kind == TK_ID) p->p++;
            parse_enum_body(p);
            accept(p, ';');
            return;
        }
        if (is_type_start(p)) {
            bool c = is_id(t, "const");
            Type *bt = base_type(p);
            if (accept(p, ';')) return;
            declaration(p, bt, c);
            p->last_expr = false;
            return;
        }
    }
    // expression statement
    Token *at = cur(p);
    V v = expr(p);
    if (!is_op(cur(p), ';') && cur(p)->kind != TK_EOF) {
        Token *bad = cur(p);
        error_at(p, bad, "expected ';' before '%.*s'", bad->len, bad->s);
    }
    accept(p, ';');
    (void)at;
    if (!p->in_func && p->scope == 0) {
        v = rval(p, v);
        p->last_expr = !v.assign && v.t->kind != TY_VOID;
        p->last_type = v.t;
        if (p->last_expr) {
            EMIT(0x48, 0xB9); e64(p, (u64)&p->ctx->last_value);    // mov rcx, &last_value
            EMIT(0x48, 0x89, 0x01);                                  // mov [rcx], rax
        }
    }
}

// ================================================================ entry points

static bool compile(ClayCtx *c, const char *src, const char *file, char *err, usize errcap, void **out_code, P *pp) {
    char *fixed = img_bareword_fix(src);   // PrintImg(cat.png) -> PrintImg("cat.png"); kept, the tokens point into it
    if (fixed) src = fixed;
    P *p = pp;
    memset(p, 0, sizeof *p);
    p->ctx = c;
    p->file = file;
    p->src = src;
    p->err = err;
    p->errcap = errcap;
    Emit e = { NULL, 0, 0 };
    p->e = &e;
    if (k_setjmp(p->jb)) {
        kfree(e.buf);
        tmp_free_all(p);
        return false;
    }
    lex(p, src);
    p->lang = lang_of(file);
    if (p->lang) {
        static const struct { const char *n; Type *t; } cty[] = {
            { "size_t", &T_u64 }, { "ssize_t", &T_int }, { "ptrdiff_t", &T_int }, { "intptr_t", &T_int },
            { "uintptr_t", &T_u64 }, { "int8_t", &T_i8 }, { "uint8_t", &T_u8 }, { "int16_t", &T_i16 },
            { "uint16_t", &T_u16 }, { "int32_t", &T_i32 }, { "uint32_t", &T_u32 }, { "int64_t", &T_int },
            { "uint64_t", &T_u64 }, { "FILE", &T_u8 }, { "time_t", &T_int }, { "clock_t", &T_int },
            { "wchar_t", &T_i32 },
        };
        for (int i = 0; i < COUNT(cty); i++)
            if (!ctx_find(c, cty[i].n, (int)strlen(cty[i].n))) ctx_add(c, cty[i].n, (int)strlen(cty[i].n), S_TYPE)->type = cty[i].t;
        preprocess(p);
    }
    int frame_at;
    prologue(p, &frame_at);
    while (cur(p)->kind != TK_EOF) statement(p);
    EMIT(0x31, 0xC0);
    epilogue(p);
    patch32(p, frame_at, (u32)((p->frame + 15) & ~15));
    *out_code = finish_code(p);
    kfree(e.buf);
    tmp_free_all(p);
    return true;
}

bool clay_run(ClayCtx *c, const char *src, const char *file, bool repl, char *err, usize errcap) {
    P p;
    void *code;
    err[0] = 0;
    c->last_type = NULL;
    if (!compile(c, src, file, err, errcap, &code, &p)) return false;
    if (c->no_run) return true;
    i64 r = clay_call(code, NULL, 0);
    (void)r;
    if (p.lang && !repl) {
        // C and C++ programs start at main(argc, argv)
        Sym *m = ctx_find(c, "main", 4);
        if (m && m->kind == S_FUNC && m->fn->defined) {
            char *argv_buf = kmalloc(256);
            strlcpy(argv_buf, g_cur->argline, 256);
            char **argv = kcalloc(sizeof(char *) * 34);
            int argc = 0;
            argv[argc++] = (char *)file;
            for (char *s = argv_buf; *s && argc < 32;) {
                while (*s == ' ') *s++ = 0;
                if (!*s) break;
                argv[argc++] = s;
                while (*s && *s != ' ') s++;
            }
            i64 args[2] = { argc, (i64)argv };
            clay_call((void *)*m->fn->slot, args, MIN(m->fn->np, 2));
        }
    }
    if (repl && p.last_expr && p.last_type) {
        Type *t = p.last_type;
        i64 v = c->last_value;
        Term *term = task_term(g_cur, true);
        term_color(term, 246, -1);
        if (t->kind == TY_FLOAT) {
            char b[40];
            fmt_double(b, sizeof b, bits_to_f(v), 10, 'g');
            term_printf(term, "= %s\n", b);
        } else if (t->kind == TY_PTR && t->base->kind == TY_INT && t->base->size == 1 && v) {
            term_printf(term, "= \"%.60s\"\n", (const char *)v);
        } else if (t->kind == TY_PTR) {
            term_printf(term, "= %p\n", (void *)v);
        } else if (t->uns && t->size == 8) {
            term_printf(term, "= %llu\n", (u64)v);
        } else {
            term_printf(term, "= %lld\n", v);
        }
        term_color(term, C_BLUE, -1);
    }
    return true;
}

bool clay_run_file(ClayCtx *c, const char *path, char *err, usize errcap) {
    FsNode *n = fs_lookup(g_cur->cwd, path);
    if (!n || n->dir) {
        snprintf(err, errcap, "cannot find %s", path);
        return false;
    }
    char abs[256];
    fs_path_of(n, abs, sizeof abs);
    if (str_ends_with(abs, ".asm") || str_ends_with(abs, ".s")) {
        char *src = kmalloc(n->size + 1);
        memcpy(src, n->data, n->size);
        src[n->size] = 0;
        bool ok = asm_run(src, (int)n->size, abs, !c->no_run, err, errcap);
        kfree(src);
        return ok;
    }
    // copy: the file could change while it runs
    char *src = kmalloc(n->size + 1);
    memcpy(src, n->data, n->size);
    src[n->size] = 0;
    bool ok = clay_run(c, src, abs, false, err, errcap);
    kfree(src);
    return ok;
}

bool clay_check(const char *src, const char *file, char *err, usize errcap, int *line) {
    ClayCtx *c = clay_new();
    c->no_run = true;
    P p;
    void *code;
    bool ok = (str_ends_with(file, ".asm") || str_ends_with(file, ".s"))
                  ? asm_run(src, (int)strlen(src), file, false, err, errcap)
                  : compile(c, src, file, err, errcap, &code, &p);
    clay_free(c);
    if (!ok && line) {
        // "file:LINE:COL: message"
        const char *q = err + strlen(file);
        *line = (*q == ':') ? (int)strtoll(q + 1, NULL, 10) : 0;
    }
    return ok;
}
