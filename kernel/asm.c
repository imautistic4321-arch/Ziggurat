// asm.c - an x86-64 assembler, NASM-style Intel syntax. Assembles .asm
// programs and asm { } blocks inside Clay / C code. The output is position
// independent: jumps and labels are relative, and outside things (built-ins,
// Clay globals) are reached through absolute addresses below 2 GB.
//
// A program can call any built-in by name ("call Print"): arguments go in
// rdi, rsi, rdx, rcx, r8, r9 and the result comes back in rax.
#include "clay.h"

#define MAXLAB 1024

typedef struct {
    char name[48];
    i64 value;
    bool is_equ;
} Label;

typedef struct {
    const char *src;
    int len;
    const char *file;
    int line0;
    AsmEnv *env;
    u8 *out;
    int n, cap;
    int pass;
    Label labels[MAXLAB];
    int nlab;
    char scope[48];
    char *err;
    int errcap;
    int line;
    u64 jb[10];
    int ins_start;
} As;

static void aerr(As *a, const char *fmt, ...) __attribute__((noreturn));
static void aerr(As *a, const char *fmt, ...) {
    char m[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    snprintf(a->err, a->errcap, "%s:%d: %s", a->file, a->line0 + a->line, m);
    k_longjmp(a->jb, 1);
}

static void ob(As *a, u8 b) {
    if (a->n == a->cap) {
        int nc = a->cap ? a->cap * 2 : 4096;
        u8 *nb = kmalloc(nc);
        if (a->out) memcpy(nb, a->out, a->n);
        kfree(a->out);
        a->out = nb;
        a->cap = nc;
    }
    a->out[a->n++] = b;
}
static void o16(As *a, u32 v) { ob(a, (u8)v); ob(a, (u8)(v >> 8)); }
static void o32(As *a, u32 v) { for (int i = 0; i < 4; i++) ob(a, (u8)(v >> (8 * i))); }
static void o64(As *a, u64 v) { for (int i = 0; i < 8; i++) ob(a, (u8)(v >> (8 * i))); }

// ------------------------------------------------------------------ registers

typedef struct { const char *name; int num, size; bool high; } RegDef;
static const RegDef regs[] = {
    { "rax", 0, 8 }, { "rcx", 1, 8 }, { "rdx", 2, 8 }, { "rbx", 3, 8 }, { "rsp", 4, 8 }, { "rbp", 5, 8 },
    { "rsi", 6, 8 }, { "rdi", 7, 8 }, { "r8", 8, 8 }, { "r9", 9, 8 }, { "r10", 10, 8 }, { "r11", 11, 8 },
    { "r12", 12, 8 }, { "r13", 13, 8 }, { "r14", 14, 8 }, { "r15", 15, 8 },
    { "eax", 0, 4 }, { "ecx", 1, 4 }, { "edx", 2, 4 }, { "ebx", 3, 4 }, { "esp", 4, 4 }, { "ebp", 5, 4 },
    { "esi", 6, 4 }, { "edi", 7, 4 }, { "r8d", 8, 4 }, { "r9d", 9, 4 }, { "r10d", 10, 4 }, { "r11d", 11, 4 },
    { "r12d", 12, 4 }, { "r13d", 13, 4 }, { "r14d", 14, 4 }, { "r15d", 15, 4 },
    { "ax", 0, 2 }, { "cx", 1, 2 }, { "dx", 2, 2 }, { "bx", 3, 2 }, { "sp", 4, 2 }, { "bp", 5, 2 },
    { "si", 6, 2 }, { "di", 7, 2 }, { "r8w", 8, 2 }, { "r9w", 9, 2 }, { "r10w", 10, 2 }, { "r11w", 11, 2 },
    { "r12w", 12, 2 }, { "r13w", 13, 2 }, { "r14w", 14, 2 }, { "r15w", 15, 2 },
    { "al", 0, 1 }, { "cl", 1, 1 }, { "dl", 2, 1 }, { "bl", 3, 1 }, { "spl", 4, 1 }, { "bpl", 5, 1 },
    { "sil", 6, 1 }, { "dil", 7, 1 }, { "r8b", 8, 1 }, { "r9b", 9, 1 }, { "r10b", 10, 1 }, { "r11b", 11, 1 },
    { "r12b", 12, 1 }, { "r13b", 13, 1 }, { "r14b", 14, 1 }, { "r15b", 15, 1 },
    { "ah", 4, 1, true }, { "ch", 5, 1, true }, { "dh", 6, 1, true }, { "bh", 7, 1, true },
};

static const RegDef *find_reg(const char *s, int n) {
    for (int i = 0; i < COUNT(regs); i++)
        if ((int)strlen(regs[i].name) == n && !strncasecmp(regs[i].name, s, n)) return &regs[i];
    return NULL;
}

// ------------------------------------------------------------------ operands

enum { O_NONE, O_REG, O_MEM, O_IMM };

typedef struct {
    int kind;
    int size;                  // 0 = not stated
    // register
    int reg;
    bool high;
    // memory
    int base, index, scale;    // -1 = none
    i64 disp;
    bool rip;                  // [label]: rip-relative to an internal label
    bool abs;                  // [external]: absolute address
    bool disp_label;           // disp involves a label (forces disp32)
    // immediate
    i64 imm;
    bool imm_label;            // value is an internal label address (position dependent)
    bool imm_known;            // a plain number (may use short forms)
    bool imm_ext;              // an outside symbol
} Op;

static void skip_ws(const char **p) { while (**p == ' ' || **p == '\t') (*p)++; }

static bool ident_char(char c) { return isalnum(c) || c == '_' || c == '.' || c == '$' || c == '@'; }

static Label *find_label(As *a, const char *name) {
    char full[96];
    if (name[0] == '.' && name[1] != '.') snprintf(full, sizeof full, "%s%s", a->scope, name);
    else strlcpy(full, name, sizeof full);
    for (int i = 0; i < a->nlab; i++)
        if (!strcmp(a->labels[i].name, full)) return &a->labels[i];
    return NULL;
}

// expression: terms joined by + - * ; sets flags about what it contains
typedef struct { i64 v; bool label, ext, known; } Val;

static Val parse_expr(As *a, const char **p);

static Val parse_atom(As *a, const char **p) {
    skip_ws(p);
    Val r = { 0, false, false, true };
    const char *s = *p;
    if (*s == '(') {
        (*p)++;
        r = parse_expr(a, p);
        skip_ws(p);
        if (**p == ')') (*p)++;
        return r;
    }
    if (*s == '-') { (*p)++; r = parse_atom(a, p); r.v = -r.v; return r; }
    if (*s == '\'' || *s == '"' || *s == '`') {
        char q = *s++;
        i64 v = 0;
        int k = 0;
        while (*s && *s != q && k < 8) v |= (i64)(u8)*s++ << (8 * k++);
        if (*s == q) s++;
        *p = s;
        r.v = v;
        return r;
    }
    if (isdigit(*s)) {
        const char *e;
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X' || s[1] == 'b' || s[1] == 'B')) r.v = strtoll(s, &e, 0);
        else {
            // 0FFh style hex
            const char *q = s;
            while (isxdigit(*q)) q++;
            if (*q == 'h' || *q == 'H') { r.v = strtoll(s, NULL, 16); e = q + 1; }
            else r.v = strtoll(s, &e, 10);
        }
        *p = e;
        return r;
    }
    if (*s == '$') {
        (*p)++;
        r.v = a->ins_start;
        r.label = true;
        r.known = false;
        return r;
    }
    if (ident_char(*s)) {
        char name[64];
        int n = 0;
        while (ident_char(s[n]) && n < 63) { name[n] = s[n]; n++; }
        name[n] = 0;
        *p = s + n;
        Label *l = find_label(a, name);
        if (l) {
            r.v = l->value;
            if (!l->is_equ) { r.label = true; r.known = false; }
            return r;
        }
        u64 val;
        int kind = a->env && a->env->resolve ? a->env->resolve(a->env->user, name, &val) : 0;
        if (kind == 3) {
            r.v = (i64)val;
            return r;
        }
        if (kind) {
            r.v = (i64)val;
            r.ext = true;
            r.known = false;
            return r;
        }
        if (a->pass == 1) { r.label = true; r.known = false; return r; }
        aerr(a, "unknown name '%s'", name);
    }
    aerr(a, "bad expression near '%.10s'", s);
}

static Val parse_expr(As *a, const char **p) {
    Val l = parse_atom(a, p);
    for (;;) {
        skip_ws(p);
        char op = **p;
        if (op != '+' && op != '-' && op != '*') return l;
        (*p)++;
        Val r = parse_atom(a, p);
        if (op == '+') l.v += r.v;
        else if (op == '-') { l.v -= r.v; if (l.label && r.label) { l.label = false; l.known = true; } }
        else l.v *= r.v;
        l.label = l.label || (op == '+' && r.label);
        l.ext = l.ext || r.ext;
        l.known = l.known && r.known;
    }
}

static bool word_is(const char *s, const char *w) {
    usize n = strlen(w);
    return !strncasecmp(s, w, n) && !ident_char(s[n]);
}

static int size_word(const char **p) {
    skip_ws(p);
    static const struct { const char *w; int s; } sz[] = { { "byte", 1 }, { "word", 2 }, { "dword", 4 }, { "qword", 8 } };
    for (int i = 0; i < 4; i++)
        if (word_is(*p, sz[i].w)) {
            *p += strlen(sz[i].w);
            skip_ws(p);
            if (word_is(*p, "ptr")) { *p += 3; skip_ws(p); }
            return sz[i].s;
        }
    return 0;
}

static void parse_mem(As *a, const char **p, Op *o) {
    o->kind = O_MEM;
    o->base = o->index = -1;
    o->scale = 1;
    (*p)++;                                   // [
    skip_ws(p);
    if (word_is(*p, "rel")) { *p += 3; }
    int sign = 1;
    bool any_label = false, any_ext = false;
    while (**p && **p != ']') {
        skip_ws(p);
        if (**p == '+') { sign = 1; (*p)++; continue; }
        if (**p == '-') { sign = -1; (*p)++; continue; }
        const char *s = *p;
        int n = 0;
        while (ident_char(s[n])) n++;
        const RegDef *r = n ? find_reg(s, n) : NULL;
        if (r) {
            *p += n;
            skip_ws(p);
            if (r->size != 8) aerr(a, "use 64-bit registers inside [ ]");
            if (**p == '*') {
                (*p)++;
                Val sc = parse_atom(a, p);
                o->index = r->num;
                o->scale = (int)sc.v;
            } else if (o->base < 0) {
                o->base = r->num;
            } else {
                o->index = r->num;
            }
            continue;
        }
        if (word_is(s, "rip")) { *p += 3; continue; }
        Val v = parse_atom(a, p);
        skip_ws(p);
        if (**p == '*') {                      // 8*rax
            (*p)++;
            skip_ws(p);
            const char *q = *p;
            int m = 0;
            while (ident_char(q[m])) m++;
            const RegDef *r2 = find_reg(q, m);
            if (!r2) aerr(a, "bad memory operand");
            *p += m;
            o->index = r2->num;
            o->scale = (int)v.v;
            continue;
        }
        o->disp += sign * v.v;
        any_label |= v.label;
        any_ext |= v.ext;
    }
    if (**p == ']') (*p)++;
    if (o->index == 4) aerr(a, "rsp cannot be an index register");
    if (o->scale != 1 && o->scale != 2 && o->scale != 4 && o->scale != 8) aerr(a, "scale must be 1, 2, 4 or 8");
    if (any_label && (o->base >= 0 || o->index >= 0)) aerr(a, "a label in [ ] cannot be mixed with registers");
    if (any_label && o->base < 0 && o->index < 0) o->rip = true;
    else if (o->base < 0 && o->index < 0) o->abs = true;     // [number] or [outside symbol]
    o->disp_label = any_label || any_ext;
}

static void parse_op(As *a, const char **p, Op *o) {
    memset(o, 0, sizeof *o);
    skip_ws(p);
    o->size = size_word(p);
    skip_ws(p);
    if (**p == '[') { parse_mem(a, p, o); return; }
    const char *s = *p;
    int n = 0;
    while (ident_char(s[n])) n++;
    const RegDef *r = n ? find_reg(s, n) : NULL;
    if (r) {
        *p += n;
        o->kind = O_REG;
        o->reg = r->num;
        o->size = r->size;
        o->high = r->high;
        return;
    }
    Val v = parse_expr(a, p);
    o->kind = O_IMM;
    o->imm = v.v;
    o->imm_label = v.label;
    o->imm_ext = v.ext;
    o->imm_known = v.known;
}

// ------------------------------------------------------------------ encoding

typedef struct {
    int fix_at;                // where a rip-relative disp32 sits (-1 none)
    i64 fix_target;
} Fix;

static void rex(As *a, bool w, int reg, const Op *rm, bool byte_reg_needs) {
    u8 r = 0x40;
    if (w) r |= 8;
    if (reg >= 8) r |= 4;
    if (rm->kind == O_MEM) {
        if (rm->index >= 8) r |= 2;
        if (rm->base >= 8) r |= 1;
    } else if (rm->kind == O_REG && rm->reg >= 8) r |= 1;
    if (r != 0x40 || byte_reg_needs) ob(a, r);
}

static void modrm(As *a, int reg, const Op *rm, Fix *fx) {
    reg &= 7;
    if (rm->kind == O_REG) {
        ob(a, (u8)(0xC0 | (reg << 3) | (rm->reg & 7)));
        return;
    }
    if (rm->rip) {
        ob(a, (u8)((reg << 3) | 5));
        fx->fix_at = a->n;
        fx->fix_target = rm->disp;
        o32(a, 0);
        return;
    }
    if (rm->abs) {
        ob(a, (u8)((reg << 3) | 4));
        ob(a, 0x25);
        if (rm->disp < -2147483648LL || rm->disp > 2147483647LL) aerr(a, "address too far for [ ]");
        o32(a, (u32)rm->disp);
        return;
    }
    bool need_sib = rm->index >= 0 || (rm->base & 7) == 4;
    int mod;
    if (rm->disp == 0 && !rm->disp_label && (rm->base & 7) != 5) mod = 0;
    else if (!rm->disp_label && rm->disp >= -128 && rm->disp <= 127) mod = 1;
    else mod = 2;
    if (rm->base < 0) {
        // index only: [index*scale + disp32]
        ob(a, (u8)((reg << 3) | 4));
        int ss = rm->scale == 8 ? 3 : rm->scale == 4 ? 2 : rm->scale == 2 ? 1 : 0;
        ob(a, (u8)((ss << 6) | ((rm->index & 7) << 3) | 5));
        o32(a, (u32)rm->disp);
        return;
    }
    if (need_sib) {
        ob(a, (u8)((mod << 6) | (reg << 3) | 4));
        int ss = rm->scale == 8 ? 3 : rm->scale == 4 ? 2 : rm->scale == 2 ? 1 : 0;
        int idx = rm->index >= 0 ? rm->index & 7 : 4;
        ob(a, (u8)((ss << 6) | (idx << 3) | (rm->base & 7)));
    } else {
        ob(a, (u8)((mod << 6) | (reg << 3) | (rm->base & 7)));
    }
    if (mod == 1) ob(a, (u8)rm->disp);
    else if (mod == 2) o32(a, (u32)rm->disp);
}

// emits [66] [REX] opcode bytes modrm; size decides 66/REX.W
static bool reg_field_byte_rex;    // set when the reg field holds spl/bpl/sil/dil

static void enc(As *a, int size, const u8 *opc, int nopc, int reg, const Op *rm, Fix *fx) {
    if (size == 2) ob(a, 0x66);
    bool byte_rex = size == 1 && ((rm->kind == O_REG && rm->reg >= 4 && rm->reg < 8 && !rm->high) || reg_field_byte_rex);
    reg_field_byte_rex = false;
    rex(a, size == 8, reg, rm, byte_rex);
    for (int i = 0; i < nopc; i++) ob(a, opc[i]);
    modrm(a, reg, rm, fx);
}

static bool fits8(i64 v) { return v >= -128 && v <= 127; }

static void imm_of(As *a, i64 v, int bytes) {
    if (bytes == 1) ob(a, (u8)v);
    else if (bytes == 2) o16(a, (u32)v);
    else o32(a, (u32)v);
}

static const char *cc_names[] = {
    "o", "no", "b", "ae", "e", "ne", "be", "a", "s", "ns", "p", "np", "l", "ge", "le", "g",
};
static int cond_code(const char *s) {
    static const struct { const char *n; int c; } al[] = {
        { "c", 2 }, { "nae", 2 }, { "nb", 3 }, { "nc", 3 }, { "z", 4 }, { "nz", 5 }, { "na", 6 },
        { "nbe", 7 }, { "pe", 10 }, { "po", 11 }, { "nge", 12 }, { "nl", 13 }, { "ng", 14 }, { "nle", 15 },
    };
    for (int i = 0; i < 16; i++) if (!strcasecmp(s, cc_names[i])) return i;
    for (int i = 0; i < COUNT(al); i++) if (!strcasecmp(s, al[i].n)) return al[i].c;
    return -1;
}

static int op_size(As *a, Op *x, Op *y) {
    int s = 0;
    if (x->kind == O_REG) s = x->size;
    else if (y && y->kind == O_REG) s = y->size;
    if (!s) s = x->size ? x->size : (y ? y->size : 0);
    if (!s) aerr(a, "say how big the operand is (byte, word, dword or qword)");
    return s;
}

static void finish_fix(As *a, Fix *fx) {
    if (fx->fix_at < 0) return;
    i64 rel = fx->fix_target - a->n;
    if (a->pass == 3) {
        u32 v = (u32)rel;
        for (int i = 0; i < 4; i++) a->out[fx->fix_at + i] = (u8)(v >> (8 * i));
    }
}

static void need_ops(As *a, int have, int want, const char *m) {
    if (have != want) aerr(a, "%s takes %d operand%s", m, want, want == 1 ? "" : "s");
}

static void rel32_to(As *a, i64 target) {
    i64 rel = target - (a->n + 4);
    o32(a, (u32)rel);
}

static void emit_ins(As *a, const char *m, Op *ops, int nops) {
    Fix fx = { -1, 0 };
    Op *x = &ops[0], *y = &ops[1];
    static const char *alu[] = { "add", "or", "adc", "sbb", "and", "sub", "xor", "cmp" };
    for (int k = 0; k < 8; k++) {
        if (strcasecmp(m, alu[k])) continue;
        need_ops(a, nops, 2, m);
        int s = op_size(a, x, y);
        if (y->kind == O_IMM) {
            if (y->imm_label) aerr(a, "use lea to get a label's address");
            if (s == 1) { u8 o = 0x80; enc(a, 1, &o, 1, k, x, &fx); ob(a, (u8)y->imm); }
            else if (y->imm_known && fits8(y->imm)) { u8 o = 0x83; enc(a, s, &o, 1, k, x, &fx); ob(a, (u8)y->imm); }
            else { u8 o = 0x81; enc(a, s, &o, 1, k, x, &fx); imm_of(a, y->imm, s == 2 ? 2 : 4); }
        } else if (y->kind == O_REG) {
            u8 o = (u8)(k * 8 + (s == 1 ? 0 : 1));
            reg_field_byte_rex = s == 1 && y->reg >= 4 && y->reg < 8 && !y->high;
            enc(a, s, &o, 1, y->reg, x, &fx);
        } else if (x->kind == O_REG) {
            u8 o = (u8)(k * 8 + (s == 1 ? 2 : 3));
            reg_field_byte_rex = s == 1 && x->reg >= 4 && x->reg < 8 && !x->high;
            enc(a, s, &o, 1, x->reg, y, &fx);
        } else aerr(a, "%s cannot take two memory operands", m);
        finish_fix(a, &fx);
        return;
    }
    if (!strcasecmp(m, "mov")) {
        need_ops(a, nops, 2, m);
        int s = op_size(a, x, y);
        if (y->kind == O_IMM) {
            if (x->kind == O_REG) {
                if (y->imm_label) {                    // mov reg, label  ->  lea reg, [rip + label]
                    Op mem = { 0 };
                    mem.kind = O_MEM; mem.rip = true; mem.disp = y->imm; mem.base = mem.index = -1;
                    u8 o = 0x8D;
                    enc(a, 8, &o, 1, x->reg, &mem, &fx);
                    finish_fix(a, &fx);
                    return;
                }
                if (s == 8) {
                    if (y->imm >= -2147483648LL && y->imm <= 2147483647LL && (y->imm_known || y->imm_ext)) {
                        u8 o = 0xC7;
                        enc(a, 8, &o, 1, 0, x, &fx);
                        o32(a, (u32)y->imm);
                    } else {
                        ob(a, (u8)(0x48 | (x->reg >= 8 ? 1 : 0)));
                        ob(a, (u8)(0xB8 + (x->reg & 7)));
                        o64(a, (u64)y->imm);
                    }
                } else if (s == 1) {
                    if (x->reg >= 8 || (x->reg >= 4 && !x->high)) ob(a, (u8)(0x40 | (x->reg >= 8 ? 1 : 0)));
                    ob(a, (u8)(0xB0 + (x->reg & 7)));
                    ob(a, (u8)y->imm);
                } else {
                    if (s == 2) ob(a, 0x66);
                    if (x->reg >= 8) ob(a, 0x41);
                    ob(a, (u8)(0xB8 + (x->reg & 7)));
                    imm_of(a, y->imm, s);
                }
            } else {
                if (y->imm_label) aerr(a, "cannot store a label's address directly; lea it into a register first");
                u8 o = s == 1 ? 0xC6 : 0xC7;
                enc(a, s, &o, 1, 0, x, &fx);
                imm_of(a, y->imm, s == 8 ? 4 : s);
            }
        } else if (y->kind == O_REG) {
            u8 o = s == 1 ? 0x88 : 0x89;
            reg_field_byte_rex = s == 1 && y->reg >= 4 && y->reg < 8 && !y->high;
            enc(a, s, &o, 1, y->reg, x, &fx);
        } else if (x->kind == O_REG) {
            u8 o = s == 1 ? 0x8A : 0x8B;
            reg_field_byte_rex = s == 1 && x->reg >= 4 && x->reg < 8 && !x->high;
            enc(a, s, &o, 1, x->reg, y, &fx);
        } else aerr(a, "mov cannot take two memory operands");
        finish_fix(a, &fx);
        return;
    }
    if (!strcasecmp(m, "lea")) {
        need_ops(a, nops, 2, m);
        if (x->kind != O_REG || y->kind != O_MEM) aerr(a, "lea needs a register and [memory]");
        u8 o = 0x8D;
        enc(a, x->size, &o, 1, x->reg, y, &fx);
        finish_fix(a, &fx);
        return;
    }
    if (!strcasecmp(m, "test") || !strcasecmp(m, "xchg")) {
        need_ops(a, nops, 2, m);
        int s = op_size(a, x, y);
        bool t = tolower(m[0]) == 't';
        if (y->kind == O_IMM && t) {
            u8 o = s == 1 ? 0xF6 : 0xF7;
            enc(a, s, &o, 1, 0, x, &fx);
            imm_of(a, y->imm, s == 8 ? 4 : s);
        } else {
            Op *r = y->kind == O_REG ? y : x, *o2 = y->kind == O_REG ? x : y;
            if (r->kind != O_REG) aerr(a, "%s needs a register", m);
            u8 o = (u8)((t ? 0x84 : 0x86) + (s == 1 ? 0 : 1));
            enc(a, s, &o, 1, r->reg, o2, &fx);
        }
        finish_fix(a, &fx);
        return;
    }
    static const struct { const char *m; u8 op8, op, ext; } un[] = {
        { "inc", 0xFE, 0xFF, 0 }, { "dec", 0xFE, 0xFF, 1 }, { "not", 0xF6, 0xF7, 2 }, { "neg", 0xF6, 0xF7, 3 },
        { "mul", 0xF6, 0xF7, 4 }, { "div", 0xF6, 0xF7, 6 }, { "idiv", 0xF6, 0xF7, 7 },
    };
    for (int k = 0; k < COUNT(un); k++) {
        if (strcasecmp(m, un[k].m)) continue;
        need_ops(a, nops, 1, m);
        int s = op_size(a, x, NULL);
        u8 o = s == 1 ? un[k].op8 : un[k].op;
        enc(a, s, &o, 1, un[k].ext, x, &fx);
        finish_fix(a, &fx);
        return;
    }
    if (!strcasecmp(m, "imul")) {
        int s = op_size(a, x, nops > 1 ? y : NULL);
        if (nops == 1) { u8 o = s == 1 ? 0xF6 : 0xF7; enc(a, s, &o, 1, 5, x, &fx); }
        else if (nops == 2 && y->kind != O_IMM) { u8 o[2] = { 0x0F, 0xAF }; enc(a, s, o, 2, x->reg, y, &fx); }
        else {
            Op *src = nops == 3 ? y : x;
            Op *imm = nops == 3 ? &ops[2] : y;
            if (imm->imm_known && fits8(imm->imm)) { u8 o = 0x6B; enc(a, s, &o, 1, x->reg, src, &fx); ob(a, (u8)imm->imm); }
            else { u8 o = 0x69; enc(a, s, &o, 1, x->reg, src, &fx); imm_of(a, imm->imm, s == 2 ? 2 : 4); }
        }
        finish_fix(a, &fx);
        return;
    }
    static const struct { const char *m; int ext; } sh[] = {
        { "rol", 0 }, { "ror", 1 }, { "rcl", 2 }, { "rcr", 3 }, { "shl", 4 }, { "sal", 4 }, { "shr", 5 }, { "sar", 7 },
    };
    for (int k = 0; k < COUNT(sh); k++) {
        if (strcasecmp(m, sh[k].m)) continue;
        need_ops(a, nops, 2, m);
        int s = op_size(a, x, NULL);
        if (y->kind == O_REG && y->reg == 1 && y->size == 1) { u8 o = s == 1 ? 0xD2 : 0xD3; enc(a, s, &o, 1, sh[k].ext, x, &fx); }
        else if (y->kind == O_IMM && y->imm == 1) { u8 o = s == 1 ? 0xD0 : 0xD1; enc(a, s, &o, 1, sh[k].ext, x, &fx); }
        else if (y->kind == O_IMM) { u8 o = s == 1 ? 0xC0 : 0xC1; enc(a, s, &o, 1, sh[k].ext, x, &fx); ob(a, (u8)y->imm); }
        else aerr(a, "shift by a number or by cl");
        finish_fix(a, &fx);
        return;
    }
    if (!strcasecmp(m, "push") || !strcasecmp(m, "pop")) {
        need_ops(a, nops, 1, m);
        bool push = tolower(m[1]) == 'u';
        if (x->kind == O_REG) {
            if (x->size != 8) aerr(a, "%s needs a 64-bit register", m);
            if (x->reg >= 8) ob(a, 0x41);
            ob(a, (u8)((push ? 0x50 : 0x58) + (x->reg & 7)));
        } else if (x->kind == O_IMM && push) {
            if (x->imm_label) aerr(a, "push a label's address with lea + push");
            if (x->imm_known && fits8(x->imm)) { ob(a, 0x6A); ob(a, (u8)x->imm); }
            else { ob(a, 0x68); o32(a, (u32)x->imm); }
        } else if (x->kind == O_MEM) {
            u8 o = push ? 0xFF : 0x8F;
            enc(a, 4, &o, 1, push ? 6 : 0, x, &fx);
        } else aerr(a, "bad operand for %s", m);
        finish_fix(a, &fx);
        return;
    }
    if (!strcasecmp(m, "jmp") || !strcasecmp(m, "call")) {
        need_ops(a, nops, 1, m);
        bool call = tolower(m[0]) == 'c';
        if (x->kind == O_IMM && x->imm_ext) {
            // an outside function: through its pointer cell, call [abs32]
            ob(a, 0xFF);
            ob(a, call ? 0x14 : 0x24);
            ob(a, 0x25);
            o32(a, (u32)x->imm);
        } else if (x->kind == O_IMM) {
            ob(a, call ? 0xE8 : 0xE9);
            rel32_to(a, x->imm);
        } else {
            u8 o = 0xFF;
            enc(a, 4, &o, 1, call ? 2 : 4, x, &fx);
            finish_fix(a, &fx);
        }
        return;
    }
    if ((tolower(m[0]) == 'j' && cond_code(m + 1) >= 0)) {
        need_ops(a, nops, 1, m);
        if (x->kind != O_IMM) aerr(a, "%s needs a label", m);
        ob(a, 0x0F);
        ob(a, (u8)(0x80 + cond_code(m + 1)));
        rel32_to(a, x->imm);
        return;
    }
    if (!strncasecmp(m, "set", 3) && cond_code(m + 3) >= 0) {
        need_ops(a, nops, 1, m);
        u8 o[2] = { 0x0F, (u8)(0x90 + cond_code(m + 3)) };
        enc(a, 1, o, 2, 0, x, &fx);
        finish_fix(a, &fx);
        return;
    }
    if (!strncasecmp(m, "cmov", 4) && cond_code(m + 4) >= 0) {
        need_ops(a, nops, 2, m);
        u8 o[2] = { 0x0F, (u8)(0x40 + cond_code(m + 4)) };
        enc(a, x->size, o, 2, x->reg, y, &fx);
        finish_fix(a, &fx);
        return;
    }
    if (!strcasecmp(m, "movzx") || !strcasecmp(m, "movsx")) {
        need_ops(a, nops, 2, m);
        int from = y->size ? y->size : 1;
        u8 o[2] = { 0x0F, (u8)((tolower(m[3]) == 'z' ? 0xB6 : 0xBE) + (from == 2 ? 1 : 0)) };
        enc(a, x->size, o, 2, x->reg, y, &fx);
        finish_fix(a, &fx);
        return;
    }
    if (!strcasecmp(m, "movsxd")) {
        need_ops(a, nops, 2, m);
        u8 o = 0x63;
        enc(a, 8, &o, 1, x->reg, y, &fx);
        finish_fix(a, &fx);
        return;
    }
    if (!strcasecmp(m, "ret")) {
        if (nops) { ob(a, 0xC2); o16(a, (u32)x->imm); } else ob(a, 0xC3);
        return;
    }
    if (!strcasecmp(m, "loop")) {
        need_ops(a, nops, 1, m);
        i64 rel = x->imm - (a->n + 2);
        if (a->pass == 3 && !fits8(rel)) aerr(a, "loop target is too far (more than 127 bytes)");
        ob(a, 0xE2);
        ob(a, (u8)rel);
        return;
    }
    if (!strcasecmp(m, "in") || !strcasecmp(m, "out")) {
        need_ops(a, nops, 2, m);
        bool in = tolower(m[0]) == 'i';
        Op *r = in ? x : y, *port = in ? y : x;
        int s = r->size;
        if (s == 2) ob(a, 0x66);
        if (port->kind == O_IMM) { ob(a, (u8)((in ? 0xE4 : 0xE6) + (s == 1 ? 0 : 1))); ob(a, (u8)port->imm); }
        else ob(a, (u8)((in ? 0xEC : 0xEE) + (s == 1 ? 0 : 1)));
        return;
    }
    static const struct { const char *m; const char *bytes; int n; } simple[] = {
        { "nop", "\x90", 1 }, { "hlt", "\xF4", 1 }, { "int3", "\xCC", 1 }, { "leave", "\xC9", 1 },
        { "cqo", "\x48\x99", 2 }, { "cdq", "\x99", 1 }, { "cdqe", "\x48\x98", 2 }, { "cld", "\xFC", 1 },
        { "std", "\xFD", 1 }, { "cli", "\xFA", 1 }, { "sti", "\xFB", 1 }, { "pause", "\xF3\x90", 2 },
        { "movsb", "\xA4", 1 }, { "stosb", "\xAA", 1 }, { "lodsb", "\xAC", 1 }, { "movsq", "\x48\xA5", 2 },
        { "stosq", "\x48\xAB", 2 }, { "lodsq", "\x48\xAD", 2 }, { "rdtsc", "\x0F\x31", 2 }, { "cpuid", "\x0F\xA2", 2 },
        { "pushfq", "\x9C", 1 }, { "popfq", "\x9D", 1 },
    };
    for (int k = 0; k < COUNT(simple); k++)
        if (!strcasecmp(m, simple[k].m)) {
            for (int i = 0; i < simple[k].n; i++) ob(a, (u8)simple[k].bytes[i]);
            return;
        }
    if (!strcasecmp(m, "int")) { ob(a, 0xCD); ob(a, (u8)x->imm); return; }
    aerr(a, "unknown instruction '%s'", m);
}

// ------------------------------------------------------------------ lines

static void add_label(As *a, const char *name, i64 v, bool equ) {
    char full[96];
    if (name[0] == '.') snprintf(full, sizeof full, "%s%s", a->scope, name);
    else {
        strlcpy(full, name, sizeof full);
        if (!equ) strlcpy(a->scope, name, sizeof a->scope);
    }
    Label *l = find_label(a, full);
    if (a->pass == 1) {
        if (l && !equ) aerr(a, "label '%s' defined twice", full);
        if (!l) {
            if (a->nlab == MAXLAB) aerr(a, "too many labels");
            l = &a->labels[a->nlab++];
            strlcpy(l->name, full, sizeof l->name);
        }
    }
    if (l) {
        l->value = v;
        l->is_equ = equ;
    }
}

static void data(As *a, int size, const char *p) {
    for (;;) {
        skip_ws(&p);
        if (!*p || *p == ';') return;
        if ((*p == '"' || *p == '\'' || *p == '`') && size == 1) {
            char q = *p++;
            while (*p && *p != q) {
                char c = *p++;
                if (q == '`' && c == '\\' && *p) {
                    c = *p++;
                    c = c == 'n' ? '\n' : c == 't' ? '\t' : c == '0' ? 0 : c == 'r' ? '\r' : c;
                }
                ob(a, (u8)c);
            }
            if (*p == q) p++;
        } else {
            Val v = parse_expr(a, &p);
            if (size == 1) ob(a, (u8)v.v);
            else if (size == 2) o16(a, (u32)v.v);
            else if (size == 4) o32(a, (u32)v.v);
            else o64(a, (u64)v.v);
        }
        skip_ws(&p);
        if (*p == ',') { p++; continue; }
        return;
    }
}

static bool directive(As *a, const char *w, const char *rest) {
    static const struct { const char *d; int size; bool res; } dd[] = {
        { "db", 1, false }, { "dw", 2, false }, { "dd", 4, false }, { "dq", 8, false },
        { "resb", 1, true }, { "resw", 2, true }, { "resd", 4, true }, { "resq", 8, true },
    };
    for (int i = 0; i < COUNT(dd); i++) {
        if (strcasecmp(w, dd[i].d)) continue;
        if (dd[i].res) {
            const char *p = rest;
            Val v = parse_expr(a, &p);
            for (i64 k = 0; k < v.v * dd[i].size; k++) ob(a, 0);
        } else {
            data(a, dd[i].size, rest);
        }
        return true;
    }
    if (!strcasecmp(w, "align")) {
        const char *p = rest;
        Val v = parse_expr(a, &p);
        while (v.v > 0 && a->n % v.v) ob(a, 0x90);
        return true;
    }
    static const char *ignored[] = { "section", "segment", "global", "extern", "bits", "default", "org", "use64", "[bits", "[section" };
    for (int i = 0; i < COUNT(ignored); i++) if (!strcasecmp(w, ignored[i])) return true;
    return false;
}

static void do_line(As *a, char *line);

static void do_statement(As *a, const char *w, char *rest) {
    if (directive(a, w, rest)) return;
    // operands, split by commas outside brackets and quotes
    Op ops[3];
    int nops = 0;
    char *p = rest;
    skip_ws((const char **)&p);
    while (*p && *p != ';') {
        if (nops == 3) aerr(a, "too many operands");
        char buf[160];
        int n = 0, depth = 0;
        char q = 0;
        while (*p && n < 159) {
            if (q) { if (*p == q) q = 0; }
            else if (*p == '\'' || *p == '"') q = *p;
            else if (*p == '[') depth++;
            else if (*p == ']') depth--;
            else if ((*p == ',' && depth == 0) || *p == ';') break;
            buf[n++] = *p++;
        }
        buf[n] = 0;
        const char *bp = buf;
        a->ins_start = a->n;
        parse_op(a, &bp, &ops[nops++]);
        if (*p == ',') p++;
        else break;
    }
    a->ins_start = a->n;
    if (!strcasecmp(w, "rep") || !strcasecmp(w, "repe") || !strcasecmp(w, "repz") || !strcasecmp(w, "repne") || !strcasecmp(w, "repnz")) {
        ob(a, tolower(w[3]) == 'n' ? 0xF2 : 0xF3);
        do_line(a, rest);
        return;
    }
    emit_ins(a, w, ops, nops);
}

static void do_line(As *a, char *line) {
    char *p = line;
    skip_ws((const char **)&p);
    if (!*p || *p == ';') return;
    // first word
    char w[64];
    int n = 0;
    while (ident_char(p[n]) && n < 63) { w[n] = p[n]; n++; }
    w[n] = 0;
    char *after = p + n;
    if (n && *after == ':') {                               // label:
        add_label(a, w, a->n, false);
        do_line(a, after + 1);
        return;
    }
    if (!n) aerr(a, "cannot read '%.20s'", p);
    char *q = after;
    skip_ws((const char **)&q);
    char w2[16];
    int m = 0;
    while (ident_char(q[m]) && m < 15) { w2[m] = q[m]; m++; }
    w2[m] = 0;
    if (m && !strcasecmp(w2, "equ")) {
        const char *e = q + m;
        Val v = parse_expr(a, &e);
        add_label(a, w, v.v, true);
        return;
    }
    // "name db ..." without a colon
    static const char *dws[] = { "db", "dw", "dd", "dq", "resb", "resw", "resd", "resq", "times" };
    for (int i = 0; i < COUNT(dws); i++)
        if (m && !strcasecmp(w2, dws[i]) && !find_reg(w, n)) {
            add_label(a, w, a->n, false);
            do_line(a, q);
            return;
        }
    if (!strcasecmp(w, "times")) {
        const char *e = after;
        Val v = parse_expr(a, &e);
        char rest[256];
        strlcpy(rest, e, sizeof rest);
        for (i64 k = 0; k < v.v; k++) do_line(a, rest);
        return;
    }
    do_statement(a, w, after);
}

static void run_pass(As *a) {
    a->n = 0;
    a->scope[0] = 0;
    a->line = 0;
    const char *s = a->src, *end = a->src + a->len;
    while (s < end) {
        const char *e = s;
        while (e < end && *e != '\n') e++;
        char line[512];
        int n = MIN((int)(e - s), 511);
        memcpy(line, s, n);
        line[n] = 0;
        // strip comments (not inside quotes)
        char q = 0;
        for (int i = 0; i < n; i++) {
            if (q) { if (line[i] == q) q = 0; continue; }
            if (line[i] == '\'' || line[i] == '"' || line[i] == '`') q = line[i];
            else if (line[i] == ';' || (line[i] == '/' && line[i + 1] == '/')) { line[i] = 0; break; }
        }
        a->line++;
        do_line(a, line);
        s = e + 1;
    }
}

int asm_assemble(const char *src, int len, const char *file, int line0, AsmEnv *env, u8 **out, char *err, int errcap) {
    As *a = kcalloc(sizeof *a);
    a->src = src;
    a->len = len;
    a->file = file;
    a->line0 = line0;
    a->env = env;
    a->err = err;
    a->errcap = errcap;
    if (k_setjmp(a->jb)) {
        kfree(a->out);
        kfree(a);
        return -1;
    }
    a->pass = 1;                 // collect labels and constants
    run_pass(a);
    a->pass = 2;                 // settle instruction sizes now that every constant is known
    run_pass(a);
    a->pass = 3;                 // final bytes
    run_pass(a);
    int n = a->n;
    *out = a->out;
    if (env) {
        Label *m = find_label(a, "main");
        if (!m) m = find_label(a, "_start");
        env->entry = m ? (int)m->value : 0;
    }
    kfree(a);
    return n;
}
