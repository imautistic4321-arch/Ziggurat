// disasm.c - an x86-64 disassembler, for Uf(): it turns the machine code Clay
// makes (and most of what GCC makes for the kernel) back into Intel-syntax
// assembly. Unknown bytes come out as "db 0x..".
#include "kernel.h"

static const char *r64[16] = { "rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi",
                               "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15" };
static const char *r32[16] = { "eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi",
                               "r8d", "r9d", "r10d", "r11d", "r12d", "r13d", "r14d", "r15d" };
static const char *r16[16] = { "ax", "cx", "dx", "bx", "sp", "bp", "si", "di",
                               "r8w", "r9w", "r10w", "r11w", "r12w", "r13w", "r14w", "r15w" };
static const char *r8x[16] = { "al", "cl", "dl", "bl", "spl", "bpl", "sil", "dil",
                               "r8b", "r9b", "r10b", "r11b", "r12b", "r13b", "r14b", "r15b" };
static const char *r8o[8]  = { "al", "cl", "dl", "bl", "ah", "ch", "dh", "bh" };
static const char *ccs[16] = { "o", "no", "b", "ae", "e", "ne", "be", "a",
                               "s", "ns", "p", "np", "l", "ge", "le", "g" };
static const char *alu[8]  = { "add", "or", "adc", "sbb", "and", "sub", "xor", "cmp" };
static const char *shf[8]  = { "rol", "ror", "rcl", "rcr", "shl", "shr", "sal", "sar" };
static const char *grp3[8] = { "test", "test", "not", "neg", "mul", "imul", "div", "idiv" };

typedef struct {
    const u8 *p, *start;
    u64 addr;
    int rex, osz;                 // operand size 2, 4 or 8
    bool p66, pf2, pf3;
    int mod, reg, rm, base, index, scale;
    i32 disp;
    bool mem, rip;
    u64 note;                     // an address worth naming
    bool has_note;
} D;

static i32 rd32(D *d) { i32 v; memcpy(&v, d->p, 4); d->p += 4; return v; }
static i16 rd16(D *d) { i16 v; memcpy(&v, d->p, 2); d->p += 2; return v; }
static i8  rd8(D *d)  { return (i8)*d->p++; }
static u64 rd64(D *d) { u64 v; memcpy(&v, d->p, 8); d->p += 8; return v; }

static const char *rn(D *d, int r, int size) {
    switch (size) {
    case 8: return r64[r];
    case 4: return r32[r];
    case 2: return r16[r];
    default: return (d->rex || r >= 8) ? r8x[r] : r8o[r];
    }
}

static void modrm(D *d) {
    u8 m = *d->p++;
    d->mod = m >> 6;
    d->reg = ((m >> 3) & 7) | ((d->rex & 4) << 1);
    d->rm = m & 7;
    d->mem = d->mod != 3;
    d->rip = false;
    d->index = -1;
    d->base = -1;
    d->scale = 1;
    d->disp = 0;
    if (!d->mem) {
        d->rm |= (d->rex & 1) << 3;
        return;
    }
    if (d->rm == 4) {
        u8 s = *d->p++;
        d->scale = 1 << (s >> 6);
        int idx = ((s >> 3) & 7) | ((d->rex & 2) << 2);
        d->index = idx == 4 ? -1 : idx;
        int b = s & 7;
        if (b == 5 && d->mod == 0) d->disp = rd32(d);
        else d->base = b | ((d->rex & 1) << 3);
    } else if (d->rm == 5 && d->mod == 0) {
        d->rip = true;
        d->disp = rd32(d);
    } else {
        d->base = d->rm | ((d->rex & 1) << 3);
    }
    if (d->mod == 1) d->disp = rd8(d);
    else if (d->mod == 2) d->disp = rd32(d);
}

static void hexs(char *o, int cap, i64 v) {
    if (v > -10 && v < 10) snprintf(o, cap, "%lld", v);
    else if (v < 0) snprintf(o, cap, "-0x%llx", (u64)-v);
    else snprintf(o, cap, "0x%llx", (u64)v);
}

// the r/m operand; size 0 = no size word (lea), xmm = register is an xmm one.
// Called after the immediate is read, so rip-relative targets are right.
static void E(D *d, char *o, int cap, int size, bool xmm) {
    if (!d->mem) {
        if (xmm) snprintf(o, cap, "xmm%d", d->rm);
        else strlcpy(o, rn(d, d->rm, size), cap);
        return;
    }
    const char *sz = size == 1 ? "byte " : size == 2 ? "word " : size == 4 ? "dword " : size == 8 ? "qword " : size == 16 ? "xmmword " : "";
    char in[80] = "";
    if (d->rip) {
        u64 t = d->addr + (u64)(d->p - d->start) + (i64)d->disp;
        snprintf(in, sizeof in, "0x%llx", t);
        d->note = t;
        d->has_note = true;
    } else {
        if (d->base >= 0) strlcat(in, r64[d->base], sizeof in);
        if (d->index >= 0) {
            if (in[0]) strlcat(in, "+", sizeof in);
            strlcat(in, r64[d->index], sizeof in);
            if (d->scale > 1) {
                char s[8];
                snprintf(s, sizeof s, "*%d", d->scale);
                strlcat(in, s, sizeof in);
            }
        }
        if (d->disp || !in[0]) {
            char s[24];
            if (!in[0]) snprintf(s, sizeof s, "0x%x", (u32)d->disp);
            else if (d->disp < 0) snprintf(s, sizeof s, "-0x%x", (u32)-d->disp);
            else snprintf(s, sizeof s, "+0x%x", (u32)d->disp);
            strlcat(in, s, sizeof in);
        }
    }
    snprintf(o, cap, "%s[%s]", sz, in);
}

static void G(D *d, char *o, int cap, int size) { strlcpy(o, rn(d, d->reg, size), cap); }
static void X(D *d, char *o, int cap) { snprintf(o, cap, "xmm%d", d->reg); }

static void put(char *out, int cap, const char *mn, const char *a, const char *b, const char *c) {
    if (!a || !a[0]) snprintf(out, cap, "%s", mn);
    else if (!b || !b[0]) snprintf(out, cap, "%-7s %s", mn, a);
    else if (!c || !c[0]) snprintf(out, cap, "%-7s %s, %s", mn, a, b);
    else snprintf(out, cap, "%-7s %s, %s, %s", mn, a, b, c);
}

// imm of an "Iz" operand: 16 bits with 0x66, else 32 sign-extended
static i64 iz(D *d) { return d->osz == 2 ? rd16(d) : rd32(d); }

static const char *sse_sfx(D *d) { return d->pf3 ? "ss" : d->pf2 ? "sd" : d->p66 ? "pd" : "ps"; }
static int sse_size(D *d) { return d->pf3 ? 4 : d->pf2 ? 8 : 16; }

static bool two_byte(D *d, char *out, int cap) {
    u8 op = *d->p++;
    char a[96] = "", b[96] = "", mn[24];
    if (op >= 0x80 && op <= 0x8F) {
        i32 rel = rd32(d);
        u64 t = d->addr + (u64)(d->p - d->start) + (i64)rel;
        snprintf(mn, sizeof mn, "j%s", ccs[op & 15]);
        snprintf(a, sizeof a, "0x%llx", t);
        d->note = t; d->has_note = true;
        put(out, cap, mn, a, 0, 0);
        return true;
    }
    if (op >= 0x90 && op <= 0x9F) {
        modrm(d);
        snprintf(mn, sizeof mn, "set%s", ccs[op & 15]);
        E(d, a, sizeof a, 1, false);
        put(out, cap, mn, a, 0, 0);
        return true;
    }
    if (op >= 0x40 && op <= 0x4F) {
        modrm(d);
        snprintf(mn, sizeof mn, "cmov%s", ccs[op & 15]);
        G(d, a, sizeof a, d->osz);
        E(d, b, sizeof b, d->osz, false);
        put(out, cap, mn, a, b, 0);
        return true;
    }
    if (op >= 0xC8 && op <= 0xCF) {
        put(out, cap, "bswap", rn(d, (op & 7) | ((d->rex & 1) << 3), d->osz), 0, 0);
        return true;
    }
    switch (op) {
    case 0x05: put(out, cap, "syscall", 0, 0, 0); return true;
    case 0x0B: put(out, cap, "ud2", 0, 0, 0); return true;
    case 0x31: put(out, cap, "rdtsc", 0, 0, 0); return true;
    case 0xA2: put(out, cap, "cpuid", 0, 0, 0); return true;
    case 0x1F: modrm(d); E(d, a, sizeof a, d->osz, false); put(out, cap, "nop", a, 0, 0); return true;
    case 0x10: case 0x11: {
        modrm(d);
        snprintf(mn, sizeof mn, "%s", d->pf3 ? "movss" : d->pf2 ? "movsd" : d->p66 ? "movupd" : "movups");
        X(d, a, sizeof a);
        E(d, b, sizeof b, sse_size(d), true);
        if (op == 0x10) put(out, cap, mn, a, b, 0); else put(out, cap, mn, b, a, 0);
        return true;
    }
    case 0x28: case 0x29:
        modrm(d);
        X(d, a, sizeof a);
        E(d, b, sizeof b, 16, true);
        if (op == 0x28) put(out, cap, d->p66 ? "movapd" : "movaps", a, b, 0);
        else put(out, cap, d->p66 ? "movapd" : "movaps", b, a, 0);
        return true;
    case 0x2A:
        modrm(d);
        X(d, a, sizeof a);
        E(d, b, sizeof b, (d->rex & 8) ? 8 : 4, false);
        put(out, cap, d->pf2 ? "cvtsi2sd" : "cvtsi2ss", a, b, 0);
        return true;
    case 0x2C: case 0x2D:
        modrm(d);
        G(d, a, sizeof a, (d->rex & 8) ? 8 : 4);
        E(d, b, sizeof b, d->pf2 ? 8 : 4, true);
        snprintf(mn, sizeof mn, "cvt%s%s2si", op == 0x2C ? "t" : "", d->pf2 ? "sd" : "ss");
        put(out, cap, mn, a, b, 0);
        return true;
    case 0x2E: case 0x2F:
        modrm(d);
        X(d, a, sizeof a);
        E(d, b, sizeof b, d->p66 ? 8 : 4, true);
        snprintf(mn, sizeof mn, "%scomis%c", op == 0x2E ? "u" : "", d->p66 ? 'd' : 's');
        put(out, cap, mn, a, b, 0);
        return true;
    case 0x51: case 0x54: case 0x55: case 0x56: case 0x57: case 0x58: case 0x59:
    case 0x5C: case 0x5D: case 0x5E: case 0x5F: {
        static const char *nm[16] = { 0, "sqrt", 0, 0, "and", "andn", "or", "xor", "add", "mul", 0, 0, "sub", "min", "div", "max" };
        modrm(d);
        snprintf(mn, sizeof mn, "%s%s", nm[op & 15], sse_sfx(d));
        X(d, a, sizeof a);
        E(d, b, sizeof b, sse_size(d), true);
        put(out, cap, mn, a, b, 0);
        return true;
    }
    case 0x5A:
        modrm(d);
        X(d, a, sizeof a);
        E(d, b, sizeof b, d->pf3 ? 4 : d->pf2 ? 8 : 16, true);
        put(out, cap, d->pf3 ? "cvtss2sd" : d->pf2 ? "cvtsd2ss" : d->p66 ? "cvtpd2ps" : "cvtps2pd", a, b, 0);
        return true;
    case 0x6E:
        modrm(d);
        X(d, a, sizeof a);
        E(d, b, sizeof b, (d->rex & 8) ? 8 : 4, false);
        put(out, cap, (d->rex & 8) ? "movq" : "movd", a, b, 0);
        return true;
    case 0x7E:
        modrm(d);
        if (d->pf3) {
            X(d, a, sizeof a);
            E(d, b, sizeof b, 8, true);
            put(out, cap, "movq", a, b, 0);
        } else {
            E(d, a, sizeof a, (d->rex & 8) ? 8 : 4, false);
            X(d, b, sizeof b);
            put(out, cap, (d->rex & 8) ? "movq" : "movd", a, b, 0);
        }
        return true;
    case 0xD6:
        modrm(d);
        E(d, a, sizeof a, 8, true);
        X(d, b, sizeof b);
        put(out, cap, "movq", a, b, 0);
        return true;
    case 0xAF:
        modrm(d);
        G(d, a, sizeof a, d->osz);
        E(d, b, sizeof b, d->osz, false);
        put(out, cap, "imul", a, b, 0);
        return true;
    case 0xB6: case 0xB7: case 0xBE: case 0xBF:
        modrm(d);
        G(d, a, sizeof a, d->osz);
        E(d, b, sizeof b, (op & 1) ? 2 : 1, false);
        put(out, cap, op < 0xB8 ? "movzx" : "movsx", a, b, 0);
        return true;
    case 0xA3: case 0xAB: case 0xB3: case 0xBB:
        modrm(d);
        E(d, a, sizeof a, d->osz, false);
        G(d, b, sizeof b, d->osz);
        put(out, cap, op == 0xA3 ? "bt" : op == 0xAB ? "bts" : op == 0xB3 ? "btr" : "btc", a, b, 0);
        return true;
    case 0xBC: case 0xBD:
        modrm(d);
        G(d, a, sizeof a, d->osz);
        E(d, b, sizeof b, d->osz, false);
        put(out, cap, d->pf3 ? (op == 0xBC ? "tzcnt" : "lzcnt") : (op == 0xBC ? "bsf" : "bsr"), a, b, 0);
        return true;
    }
    return false;
}

int disasm_one(const u8 *code, u64 addr, char *out, int cap, u64 *note) {
    D dd;
    memset(&dd, 0, sizeof dd);
    D *d = &dd;
    d->p = d->start = code;
    d->addr = addr;
    for (int k = 0; k < 4; k++) {
        u8 b = *d->p;
        if (b == 0x66) d->p66 = true;
        else if (b == 0xF2) d->pf2 = true;
        else if (b == 0xF3) d->pf3 = true;
        else if (b == 0xF0 || b == 0x2E || b == 0x3E || b == 0x26 || b == 0x36 || b == 0x64 || b == 0x65) {}
        else break;
        d->p++;
    }
    if ((*d->p & 0xF0) == 0x40) d->rex = *d->p++ & 15;
    d->osz = (d->rex & 8) ? 8 : d->p66 ? 2 : 4;
    u8 op = *d->p++;
    char a[96] = "", b[96] = "", c[32] = "", mn[24];
    bool ok = true;

    if (op < 0x40 && (op & 7) < 6) {
        const char *m = alu[op >> 3];
        switch (op & 7) {
        case 0: modrm(d); G(d, b, sizeof b, 1); E(d, a, sizeof a, 1, false); break;
        case 1: modrm(d); G(d, b, sizeof b, d->osz); E(d, a, sizeof a, d->osz, false); break;
        case 2: modrm(d); G(d, a, sizeof a, 1); E(d, b, sizeof b, 1, false); break;
        case 3: modrm(d); G(d, a, sizeof a, d->osz); E(d, b, sizeof b, d->osz, false); break;
        case 4: strlcpy(a, "al", sizeof a); hexs(b, sizeof b, rd8(d)); break;
        default: strlcpy(a, rn(d, 0, d->osz), sizeof a); hexs(b, sizeof b, iz(d)); break;
        }
        put(out, cap, m, a, b, 0);
    } else if (op >= 0x50 && op <= 0x57) {
        put(out, cap, "push", r64[(op & 7) | ((d->rex & 1) << 3)], 0, 0);
    } else if (op >= 0x58 && op <= 0x5F) {
        put(out, cap, "pop", r64[(op & 7) | ((d->rex & 1) << 3)], 0, 0);
    } else if (op >= 0x70 && op <= 0x7F) {
        i8 rel = rd8(d);
        u64 t = addr + (u64)(d->p - d->start) + rel;
        snprintf(mn, sizeof mn, "j%s", ccs[op & 15]);
        snprintf(a, sizeof a, "0x%llx", t);
        d->note = t; d->has_note = true;
        put(out, cap, mn, a, 0, 0);
    } else if (op >= 0x91 && op <= 0x97) {
        put(out, cap, "xchg", rn(d, 0, d->osz), rn(d, (op & 7) | ((d->rex & 1) << 3), d->osz), 0);
    } else if (op >= 0xB0 && op <= 0xB7) {
        hexs(b, sizeof b, (u8)rd8(d));
        put(out, cap, "mov", rn(d, (op & 7) | ((d->rex & 1) << 3), 1), b, 0);
    } else if (op >= 0xB8 && op <= 0xBF) {
        int r = (op & 7) | ((d->rex & 1) << 3);
        if (d->rex & 8) {
            u64 v = rd64(d);
            snprintf(b, sizeof b, "0x%llx", v);
            d->note = v; d->has_note = true;
            put(out, cap, "mov", r64[r], b, 0);
        } else {
            i64 v = d->osz == 2 ? (u16)rd16(d) : (u32)rd32(d);
            hexs(b, sizeof b, v);
            put(out, cap, "mov", rn(d, r, d->osz), b, 0);
        }
    } else switch (op) {
    case 0x0F:
        ok = two_byte(d, out, cap);
        break;
    case 0x63:
        modrm(d); G(d, a, sizeof a, d->osz); E(d, b, sizeof b, 4, false);
        put(out, cap, "movsxd", a, b, 0);
        break;
    case 0x68: hexs(a, sizeof a, rd32(d)); put(out, cap, "push", a, 0, 0); break;
    case 0x6A: hexs(a, sizeof a, rd8(d)); put(out, cap, "push", a, 0, 0); break;
    case 0x69: case 0x6B:
        modrm(d);
        hexs(c, sizeof c, op == 0x69 ? iz(d) : rd8(d));
        G(d, a, sizeof a, d->osz); E(d, b, sizeof b, d->osz, false);
        put(out, cap, "imul", a, b, c);
        break;
    case 0x80: case 0x81: case 0x83: {
        modrm(d);
        int sz = op == 0x80 ? 1 : d->osz;
        hexs(b, sizeof b, op == 0x81 ? iz(d) : rd8(d));
        E(d, a, sizeof a, sz, false);
        put(out, cap, alu[d->reg & 7], a, b, 0);
        break;
    }
    case 0x84: case 0x85:
        modrm(d); E(d, a, sizeof a, op == 0x84 ? 1 : d->osz, false); G(d, b, sizeof b, op == 0x84 ? 1 : d->osz);
        put(out, cap, "test", a, b, 0);
        break;
    case 0x86: case 0x87:
        modrm(d); E(d, a, sizeof a, op == 0x86 ? 1 : d->osz, false); G(d, b, sizeof b, op == 0x86 ? 1 : d->osz);
        put(out, cap, "xchg", a, b, 0);
        break;
    case 0x88: case 0x89:
        modrm(d); E(d, a, sizeof a, op == 0x88 ? 1 : d->osz, false); G(d, b, sizeof b, op == 0x88 ? 1 : d->osz);
        put(out, cap, "mov", a, b, 0);
        break;
    case 0x8A: case 0x8B:
        modrm(d); G(d, a, sizeof a, op == 0x8A ? 1 : d->osz); E(d, b, sizeof b, op == 0x8A ? 1 : d->osz, false);
        put(out, cap, "mov", a, b, 0);
        break;
    case 0x8D:
        modrm(d); G(d, a, sizeof a, d->osz); E(d, b, sizeof b, 0, false);
        put(out, cap, "lea", a, b, 0);
        break;
    case 0x8F: modrm(d); E(d, a, sizeof a, 8, false); put(out, cap, "pop", a, 0, 0); break;
    case 0x90: put(out, cap, d->pf3 ? "pause" : "nop", 0, 0, 0); break;
    case 0x98: put(out, cap, d->osz == 8 ? "cdqe" : d->osz == 4 ? "cwde" : "cbw", 0, 0, 0); break;
    case 0x99: put(out, cap, d->osz == 8 ? "cqo" : d->osz == 4 ? "cdq" : "cwd", 0, 0, 0); break;
    case 0x9C: put(out, cap, "pushf", 0, 0, 0); break;
    case 0x9D: put(out, cap, "popf", 0, 0, 0); break;
    case 0xA4: case 0xA5: case 0xAA: case 0xAB: {
        const char *base = op < 0xA8 ? "movs" : "stos";
        char sfx = (op & 1) ? (d->osz == 8 ? 'q' : d->osz == 4 ? 'd' : 'w') : 'b';
        snprintf(mn, sizeof mn, "%s%s%c", d->pf3 ? "rep " : "", base, sfx);
        put(out, cap, mn, 0, 0, 0);
        break;
    }
    case 0xA8: hexs(b, sizeof b, (u8)rd8(d)); put(out, cap, "test", "al", b, 0); break;
    case 0xA9: hexs(b, sizeof b, iz(d)); put(out, cap, "test", rn(d, 0, d->osz), b, 0); break;
    case 0xC0: case 0xC1: case 0xD0: case 0xD1: case 0xD2: case 0xD3: {
        modrm(d);
        int sz = (op & 1) ? d->osz : 1;
        if (op <= 0xC1) hexs(b, sizeof b, (u8)rd8(d));
        else if (op <= 0xD1) strlcpy(b, "1", sizeof b);
        else strlcpy(b, "cl", sizeof b);
        E(d, a, sizeof a, sz, false);
        put(out, cap, shf[d->reg & 7], a, b, 0);
        break;
    }
    case 0xC2: hexs(a, sizeof a, (u16)rd16(d)); put(out, cap, "ret", a, 0, 0); break;
    case 0xC3: put(out, cap, "ret", 0, 0, 0); break;
    case 0xC6: case 0xC7: {
        modrm(d);
        int sz = op == 0xC6 ? 1 : d->osz;
        hexs(b, sizeof b, op == 0xC6 ? (u8)rd8(d) : iz(d));
        E(d, a, sizeof a, sz, false);
        put(out, cap, "mov", a, b, 0);
        break;
    }
    case 0xC9: put(out, cap, "leave", 0, 0, 0); break;
    case 0xCC: put(out, cap, "int3", 0, 0, 0); break;
    case 0xCD: hexs(a, sizeof a, (u8)rd8(d)); put(out, cap, "int", a, 0, 0); break;
    case 0xE4: hexs(b, sizeof b, (u8)rd8(d)); put(out, cap, "in", "al", b, 0); break;
    case 0xE6: hexs(a, sizeof a, (u8)rd8(d)); put(out, cap, "out", a, "al", 0); break;
    case 0xEC: put(out, cap, "in", "al", "dx", 0); break;
    case 0xED: put(out, cap, "in", d->p66 ? "ax" : "eax", "dx", 0); break;
    case 0xEE: put(out, cap, "out", "dx", "al", 0); break;
    case 0xEF: put(out, cap, "out", "dx", d->p66 ? "ax" : "eax", 0); break;
    case 0xE8: case 0xE9: {
        i32 rel = rd32(d);
        u64 t = addr + (u64)(d->p - d->start) + (i64)rel;
        snprintf(a, sizeof a, "0x%llx", t);
        d->note = t; d->has_note = true;
        put(out, cap, op == 0xE8 ? "call" : "jmp", a, 0, 0);
        break;
    }
    case 0xEB: {
        i8 rel = rd8(d);
        u64 t = addr + (u64)(d->p - d->start) + rel;
        snprintf(a, sizeof a, "0x%llx", t);
        d->note = t; d->has_note = true;
        put(out, cap, "jmp", a, 0, 0);
        break;
    }
    case 0xF4: put(out, cap, "hlt", 0, 0, 0); break;
    case 0xFA: put(out, cap, "cli", 0, 0, 0); break;
    case 0xFB: put(out, cap, "sti", 0, 0, 0); break;
    case 0xFC: put(out, cap, "cld", 0, 0, 0); break;
    case 0xF6: case 0xF7: {
        modrm(d);
        int sz = op == 0xF6 ? 1 : d->osz;
        int r = d->reg & 7;
        if (r < 2) hexs(b, sizeof b, op == 0xF6 ? (u8)rd8(d) : iz(d));
        E(d, a, sizeof a, sz, false);
        put(out, cap, grp3[r], a, b, 0);
        break;
    }
    case 0xFE: case 0xFF: {
        modrm(d);
        int r = d->reg & 7;
        static const char *g5[8] = { "inc", "dec", "call", "callf", "jmp", "jmpf", "push", 0 };
        if (!g5[r] || (op == 0xFE && r > 1)) { ok = false; break; }
        int sz = op == 0xFE ? 1 : (r >= 2 ? 8 : d->osz);
        E(d, a, sizeof a, sz, false);
        put(out, cap, g5[r], a, 0, 0);
        break;
    }
    default:
        ok = false;
    }
    if (!ok) {
        snprintf(out, cap, "db      0x%02x", code[0]);
        if (note) *note = 0;
        return 1;
    }
    if (note) *note = d->has_note ? d->note : 0;
    return (int)(d->p - d->start);
}
