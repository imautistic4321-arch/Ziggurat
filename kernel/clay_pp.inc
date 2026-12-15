// clay_pp.inc - included by clay.c. The C/C++ front end: a preprocessor
// (#define with arguments, # and ##, #include "file", #if/#ifdef/#elif/#else,
// #undef) that runs over the token array, plus helpers the C++ features use.

enum { LANG_CLAY, LANG_C, LANG_CPP };

static int lang_of(const char *file) {
    if (str_ends_with(file, ".c") || str_ends_with(file, ".h")) return LANG_C;
    if (str_ends_with(file, ".cpp") || str_ends_with(file, ".cc") || str_ends_with(file, ".cxx") ||
        str_ends_with(file, ".hpp") || str_ends_with(file, ".hh"))
        return LANG_CPP;
    return LANG_CLAY;
}

typedef struct Macro {
    struct Macro *next;
    char name[48];
    bool func;
    int nparams;
    char params[16][32];
    Token *body;
    int nbody;
} Macro;

typedef struct {
    Token *t;
    int n, cap;
} TokBuf;

static void tb_push(P *p, TokBuf *b, const Token *t) {
    if (b->n == b->cap) {
        int nc = b->cap ? b->cap * 2 : 1024;
        Token *nt = tmp_alloc(p, sizeof(Token) * nc);
        if (b->t) memcpy(nt, b->t, sizeof(Token) * b->n);
        b->t = nt;
        b->cap = nc;
    }
    b->t[b->n++] = *t;
}

static bool tok_eq(const Token *t, const char *s) {
    return t->kind == TK_ID && (int)strlen(s) == t->len && !strncmp(t->s, s, t->len);
}

static Macro *find_macro(P *p, const Token *t) {
    if (t->kind != TK_ID) return NULL;
    for (Macro *m = p->macros; m; m = m->next)
        if ((int)strlen(m->name) == t->len && !strncmp(m->name, t->s, t->len)) return m;
    return NULL;
}

static void undef_macro(P *p, const Token *t) {
    for (Macro **mp = &p->macros; *mp; mp = &(*mp)->next)
        if ((int)strlen((*mp)->name) == t->len && !strncmp((*mp)->name, t->s, t->len)) {
            *mp = (*mp)->next;
            return;
        }
}

static Token make_ident(P *p, const char *text, const Token *at) {
    Token t = *at;
    int n = (int)strlen(text);
    char *s = tmp_alloc(p, n + 1);
    memcpy(s, text, n);
    t.s = s;
    t.len = n;
    if (isdigit(text[0])) {
        t.kind = TK_INT;
        t.ival = strtoll(text, NULL, 0);
    } else {
        t.kind = TK_ID;
    }
    return t;
}

static void tok_text(const Token *t, char *out, int cap) {
    if (t->kind == TK_STR) {
        snprintf(out, cap, "\"%s\"", t->str);
        return;
    }
    int n = MIN(t->len, cap - 1);
    memcpy(out, t->s, n);
    out[n] = 0;
}

static void pp_expand(P *p, Token *in, int n, TokBuf *out, int depth, const char *disabled[], int ndis);

// expands one macro use starting at in[*i]; returns false if it is not a use
static bool expand_one(P *p, Token *in, int n, int *i, TokBuf *out, int depth, const char *disabled[], int ndis) {
    Macro *m = find_macro(p, &in[*i]);
    if (!m) return false;
    for (int k = 0; k < ndis; k++)
        if (!strcmp(disabled[k], m->name)) return false;
    if (depth > 48) return false;
    Token *use = &in[*i];
    int j = *i + 1;
    // arguments
    int astart[16], aend[16], nargs = 0;
    if (m->func) {
        if (j >= n || !is_op(&in[j], '(')) return false;
        j++;
        int level = 0, s = j;
        while (j < n) {
            if (is_op(&in[j], '(')) level++;
            else if (is_op(&in[j], ')')) {
                if (level == 0) break;
                level--;
            } else if (is_op(&in[j], ',') && level == 0) {
                if (nargs < 16) { astart[nargs] = s; aend[nargs++] = j; }
                s = j + 1;
            }
            j++;
        }
        if (j >= n) error_at(p, use, "macro %s: missing ')'", m->name);
        if (j > s || nargs > 0) {
            if (nargs < 16) { astart[nargs] = s; aend[nargs++] = j; }
        }
        j++;                                    // past ')'
    }
    *i = j;
    // substitute
    TokBuf body = { 0 };
    for (int k = 0; k < m->nbody; k++) {
        Token *bt = &m->body[k];
        int param = -1;
        if (bt->kind == TK_ID)
            for (int q = 0; q < m->nparams; q++)
                if ((int)strlen(m->params[q]) == bt->len && !strncmp(m->params[q], bt->s, bt->len)) param = q;
        if (is_op(bt, '#') && k + 1 < m->nbody && m->func) {
            // stringify the next parameter
            Token *nx = &m->body[k + 1];
            int q = -1;
            for (int z = 0; z < m->nparams; z++)
                if ((int)strlen(m->params[z]) == nx->len && !strncmp(m->params[z], nx->s, nx->len)) q = z;
            if (q >= 0) {
                char text[512] = "";
                for (int a = (q < nargs ? astart[q] : 0); q < nargs && a < aend[q]; a++) {
                    char piece[128];
                    tok_text(&in[a], piece, sizeof piece);
                    if (text[0]) strlcat(text, " ", sizeof text);
                    strlcat(text, piece, sizeof text);
                }
                Token st = *use;
                st.kind = TK_STR;
                st.slen = (int)strlen(text);
                st.str = tmp_alloc(p, st.slen + 1);
                memcpy(st.str, text, st.slen + 1);
                tb_push(p, &body, &st);
                k++;
                continue;
            }
        }
        if (is_op(bt, '#') && k + 1 < m->nbody && is_op(&m->body[k + 1], '#')) {
            // ## : paste the previous token with the next one
            if (body.n == 0 || k + 2 >= m->nbody) { k++; continue; }
            Token *nx = &m->body[k + 2];
            char a[128], b2[128];
            tok_text(&body.t[body.n - 1], a, sizeof a);
            int q = -1;
            for (int z = 0; z < m->nparams; z++)
                if ((int)strlen(m->params[z]) == nx->len && !strncmp(m->params[z], nx->s, nx->len)) q = z;
            if (q >= 0 && q < nargs && aend[q] > astart[q]) tok_text(&in[astart[q]], b2, sizeof b2);
            else if (q >= 0) b2[0] = 0;
            else tok_text(nx, b2, sizeof b2);
            strlcat(a, b2, sizeof a);
            body.t[body.n - 1] = make_ident(p, a, use);
            k += 2;
            continue;
        }
        if (param >= 0) {
            if (param < nargs) {
                // arguments are expanded before they are substituted
                TokBuf ex = { 0 };
                pp_expand(p, in + astart[param], aend[param] - astart[param], &ex, depth + 1, disabled, ndis);
                for (int a = 0; a < ex.n; a++) tb_push(p, &body, &ex.t[a]);
            }
            continue;
        }
        Token c = *bt;
        c.line = use->line;
        c.col = use->col;
        tb_push(p, &body, &c);
    }
    // rescan with this macro switched off
    const char *dis[64];
    int nd = MIN(ndis, 63);
    for (int k = 0; k < nd; k++) dis[k] = disabled[k];
    dis[nd++] = m->name;
    pp_expand(p, body.t, body.n, out, depth + 1, dis, nd);
    return true;
}

static void pp_expand(P *p, Token *in, int n, TokBuf *out, int depth, const char *disabled[], int ndis) {
    for (int i = 0; i < n;) {
        if (in[i].kind == TK_ID) {
            if (tok_eq(&in[i], "__LINE__")) {
                Token t = in[i];
                t.kind = TK_INT;
                t.ival = in[i].line;
                tb_push(p, out, &t);
                i++;
                continue;
            }
            if (tok_eq(&in[i], "__FILE__")) {
                Token t = in[i];
                t.kind = TK_STR;
                t.slen = (int)strlen(p->file);
                t.str = (char *)p->file;
                tb_push(p, out, &t);
                i++;
                continue;
            }
            int save = i;
            if (expand_one(p, in, n, &i, out, depth, disabled, ndis)) continue;
            i = save;
        }
        tb_push(p, out, &in[i]);
        i++;
    }
}

// ---- #if expressions

typedef struct {
    P *p;
    Token *t;
    int n, i;
} PE;

static i64 pe_or(PE *e);

static i64 pe_primary(PE *e) {
    if (e->i >= e->n) return 0;
    Token *t = &e->t[e->i++];
    if (t->kind == TK_INT) return t->ival;
    if (is_op(t, '(')) {
        i64 v = pe_or(e);
        if (e->i < e->n && is_op(&e->t[e->i], ')')) e->i++;
        return v;
    }
    if (is_op(t, '!')) return !pe_primary(e);
    if (is_op(t, '-')) return -pe_primary(e);
    if (is_op(t, '~')) return ~pe_primary(e);
    return 0;          // unknown identifiers are 0
}

static i64 pe_bin(PE *e, int minp) {
    i64 l = pe_primary(e);
    for (;;) {
        if (e->i >= e->n) return l;
        Token *t = &e->t[e->i];
        int pr = bin_prec(t);
        if (pr < minp || pr < 0) return l;
        e->i++;
        i64 r = pe_bin(e, pr + 1);
        switch (t->op) {
        case OP2('|', '|'): l = l || r; break;
        case OP2('&', '&'): l = l && r; break;
        case '|': l |= r; break;
        case '^': l ^= r; break;
        case '&': l &= r; break;
        case OP2('=', '='): l = l == r; break;
        case OP2('!', '='): l = l != r; break;
        case '<': l = l < r; break;
        case '>': l = l > r; break;
        case OP2('<', '='): l = l <= r; break;
        case OP2('>', '='): l = l >= r; break;
        case OP2('<', '<'): l <<= r; break;
        case OP2('>', '>'): l >>= r; break;
        case '+': l += r; break;
        case '-': l -= r; break;
        case '*': l *= r; break;
        case '/': l = r ? l / r : 0; break;
        case '%': l = r ? l % r : 0; break;
        }
    }
}

static i64 pe_or(PE *e) {
    i64 c = pe_bin(e, 1);
    if (e->i < e->n && is_op(&e->t[e->i], '?')) {
        e->i++;
        i64 a = pe_or(e);
        if (e->i < e->n && is_op(&e->t[e->i], ':')) e->i++;
        i64 b = pe_or(e);
        return c ? a : b;
    }
    return c;
}

static i64 pp_eval(P *p, Token *line, int n) {
    // defined(X) / defined X first, then expand macros
    TokBuf pre = { 0 };
    for (int i = 0; i < n; i++) {
        if (tok_eq(&line[i], "defined")) {
            int j = i + 1;
            bool paren = j < n && is_op(&line[j], '(');
            if (paren) j++;
            Token v = line[i];
            v.kind = TK_INT;
            v.ival = j < n && find_macro(p, &line[j]) ? 1 : 0;
            tb_push(p, &pre, &v);
            i = j + (paren ? 1 : 0);
            continue;
        }
        tb_push(p, &pre, &line[i]);
    }
    TokBuf ex = { 0 };
    pp_expand(p, pre.t, pre.n, &ex, 0, NULL, 0);
    PE e = { p, ex.t, ex.n, 0 };
    return pe_or(&e);
}

static Token *lex_file(P *p, const char *src, int *n);

static void pp_run(P *p, Token *in, int n, TokBuf *out, int incdepth) {
    bool active[64];
    bool taken[64];
    int lvl = 0;
    active[0] = true;
    taken[0] = true;
    for (int i = 0; i < n;) {
        Token *t = &in[i];
        bool at_line_start = i == 0 || in[i - 1].line != t->line;
        if (is_op(t, '#') && at_line_start) {
            int e = i + 1;
            while (e < n && in[e].line == t->line && in[e].kind != TK_EOF) e++;
            Token *d = i + 1 < e ? &in[i + 1] : NULL;
            Token *args = &in[i + 2];
            int nargs = e - (i + 2);
            bool on = active[lvl];
            if (!d) { i = e; continue; }
            if (tok_eq(d, "if") || tok_eq(d, "ifdef") || tok_eq(d, "ifndef")) {
                if (lvl == 63) error_at(p, d, "#if nested too deeply");
                bool v = false;
                if (on) {
                    if (tok_eq(d, "if")) v = pp_eval(p, args, nargs) != 0;
                    else {
                        bool def = nargs > 0 && find_macro(p, args);
                        v = tok_eq(d, "ifdef") ? def : !def;
                    }
                }
                lvl++;
                active[lvl] = on && v;
                taken[lvl] = active[lvl];
            } else if (tok_eq(d, "elif")) {
                bool parent = lvl > 0 ? active[lvl - 1] : true;
                if (taken[lvl]) active[lvl] = false;
                else {
                    active[lvl] = parent && pp_eval(p, args, nargs) != 0;
                    taken[lvl] = active[lvl];
                }
            } else if (tok_eq(d, "else")) {
                bool parent = lvl > 0 ? active[lvl - 1] : true;
                active[lvl] = parent && !taken[lvl];
                taken[lvl] = true;
            } else if (tok_eq(d, "endif")) {
                if (lvl > 0) lvl--;
            } else if (!on) {
                // skipped
            } else if (tok_eq(d, "define")) {
                if (nargs < 1 || args[0].kind != TK_ID) error_at(p, d, "#define needs a name");
                undef_macro(p, &args[0]);
                Macro *m = tmp_alloc(p, sizeof *m);
                name_of(&args[0], m->name, sizeof m->name);
                int b = 1;
                // function-like only when '(' touches the name
                if (nargs > 1 && is_op(&args[1], '(') && args[1].s == args[0].s + args[0].len) {
                    m->func = true;
                    b = 2;
                    while (b < nargs && !is_op(&args[b], ')')) {
                        if (args[b].kind == TK_ID && m->nparams < 16) name_of(&args[b], m->params[m->nparams++], 32);
                        else if (is_op(&args[b], OP3('.', '.', '.')) && m->nparams < 16) strcpy(m->params[m->nparams++], "__VA_ARGS__");
                        b++;
                    }
                    b++;
                }
                m->nbody = MAX(0, nargs - b);
                m->body = tmp_alloc(p, sizeof(Token) * (m->nbody + 1));
                if (m->nbody) memcpy(m->body, args + b, sizeof(Token) * m->nbody);
                m->next = p->macros;
                p->macros = m;
            } else if (tok_eq(d, "undef")) {
                if (nargs > 0) undef_macro(p, &args[0]);
            } else if (tok_eq(d, "include")) {
                if (nargs > 0 && args[0].kind == TK_STR) {
                    if (incdepth > 16) error_at(p, d, "#include goes too deep");
                    char path[256];
                    const char *slash = strrchr(p->file, '/');
                    FsNode *f = NULL;
                    if (args[0].str[0] != '/' && slash) {
                        snprintf(path, sizeof path, "%.*s/%s", (int)(slash - p->file), p->file, args[0].str);
                        f = fs_lookup(g_cur->cwd, path);
                    }
                    if (!f) f = fs_lookup(g_cur->cwd, args[0].str);
                    if (!f || f->dir) error_at(p, &args[0], "cannot find \"%s\"", args[0].str);
                    char *src = tmp_alloc(p, f->size + 1);
                    memcpy(src, f->data, f->size);
                    src[f->size] = 0;
                    int cnt;
                    Token *tk = lex_file(p, src, &cnt);
                    pp_run(p, tk, cnt - 1, out, incdepth + 1);       // without its EOF
                }
                // #include <...>: the standard headers are built in
            } else if (tok_eq(d, "error")) {
                error_at(p, d, "#error");
            }
            // #pragma, #line, #warning: ignored
            i = e;
            continue;
        }
        if (!active[lvl]) { i++; continue; }
        if (t->kind == TK_EOF) break;
        // C++: drop "std ::"
        if (p->lang == LANG_CPP && tok_eq(t, "std") && i + 1 < n && is_op(&in[i + 1], OP2(':', ':'))) {
            i += 2;
            continue;
        }
        // ordinary tokens up to the next directive are expanded together, so a
        // macro call may span lines
        int stop = i + 1;
        while (stop < n && in[stop].kind != TK_EOF) {
            if (is_op(&in[stop], '#') && in[stop - 1].line != in[stop].line) break;
            stop++;
        }
        TokBuf tmp = { 0 };
        for (int k = i; k < stop; k++) {
            if (p->lang == LANG_CPP && tok_eq(&in[k], "std") && k + 1 < stop && is_op(&in[k + 1], OP2(':', ':'))) { k++; continue; }
            tb_push(p, &tmp, &in[k]);
        }
        pp_expand(p, tmp.t, tmp.n, out, 0, NULL, 0);
        i = stop;
    }
}

static void preprocess(P *p) {
    TokBuf out = { 0 };
    pp_run(p, p->tk, p->ntk - 1, &out, 0);
    Token eof = p->tk[p->ntk - 1];
    tb_push(p, &out, &eof);
    p->tk = out.t;
    p->ntk = out.n;
    p->p = 0;
}
