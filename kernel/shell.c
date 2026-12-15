// shell.c - the terminal. Every line is Clay code, compiled and run on the
// spot, with a few plain commands on top (ls, cd, run, edit, ...) so everyday
// things do not need parentheses and semicolons.
#include "kernel.h"

extern bool (*term_complete)(Term *t, char *buf, usize cap, int *len, int *pos);

static const char *commands[] = {
    "help", "ls", "dir", "cd", "pwd", "cat", "type", "edit", "run", "rm", "del", "mkdir", "cp",
    "mv", "cls", "clear", "ps", "kill", "mem", "reboot", "shutdown", "date", "term", "touch",
    "echo", "man", "games", "web", "view", "net", "learn", "kiln", "kbd", NULL,
};

static void color(Term *t, int c) { term_color(t, c, -1); }

static void err(Term *t, const char *fmt, const char *arg) {
    color(t, C_RED);
    term_printf(t, fmt, arg);
    color(t, C_BLUE);
}

static void shell_help(Term *t) {
    color(t, C_RED);
    term_puts(t, "Commands\n");
    color(t, C_BLUE);
    term_puts(t,
        "  ls [folder]        list files            cd folder       change folder\n"
        "  cat file           show a file           edit [file]     open the editor\n"
        "  run program [args] start a program       ps / kill id    tasks\n"
        "  mkdir, rm, cp, mv  manage files          touch file      make an empty file\n"
        "  cls                clear                 term            new terminal\n"
        "  games              the game menu         Ctrl+T          new terminal tab\n"
        "  learn              Kiln: learn Clay with lessons, challenges and quizzes\n"
        "  kbd [code]         keyboard layouts      Alt+Shift       swap the last two\n"
        "  web [address|words] the web browser      view file       read a text file or picture\n"
        "  PrintImg(cat.jpg); show a picture here   ls /Images      the pictures\n"
        "  net                network status\n"
        "  mem, date          system info           reboot, shutdown\n"
        "  man topic          read a guide in /Docs (try: man guide, man clay)\n");
    color(t, C_RED);
    term_puts(t, "Clay\n");
    color(t, C_BLUE);
    term_puts(t,
        "  Anything else is Clay code, run immediately:\n"
        "    1 + 2 * 3                          Print(\"hi %d\\n\", 42);\n"
        "    int Sq(int x) { return x * x; }    Sq(12)\n"
        "    Circle(160, 120, 50, YELLOW);      \"plain strings print themselves\\n\";\n"
        "  Help; lists every built-in function, Help(\"Line\") explains one.\n"
        "  Programs live in /Apps, /Games, /Demos. Put your own in /Home.\n"
        "  Ctrl+C stops what is running. Up/Down recall lines. Tab completes.\n");
}

static void prompt_str(Task *t, char *out, usize cap) {
    snprintf(out, cap, "%s> ", t->cwd);
}

// splits "a b c" respecting quotes; returns count
static int split(char *s, char **argv, int max) {
    int n = 0;
    while (*s && n < max) {
        while (*s == ' ') s++;
        if (!*s) break;
        if (*s == '"') {
            s++;
            argv[n++] = s;
            while (*s && *s != '"') s++;
        } else {
            argv[n++] = s;
            while (*s && *s != ' ') s++;
        }
        if (*s) *s++ = 0;
    }
    return n;
}

static void wait_child(Term *t, int id) {
    Task *self = g_cur;
    for (;;) {
        Task *c = task_get(id);
        if (!c) return;
        if (c->win || c->gwin) return;       // it opened its own window: let it run
        if (self->brk) {
            self->brk = false;
            task_kill(id);
            color(t, C_RED);
            term_puts(t, "^C\n");
            color(t, C_BLUE);
            return;
        }
        // Ctrl+C typed into this terminal reaches the child through the shared window
        if (c->term == self->term && self->win && self->win == win_focused() && g_keydown['c'] && g_keydown[KEY_CTRL])
            c->brk = true;
        task_sleep(30);
    }
}

static void run_clay(Term *t, const char *src) {
    Task *self = g_cur;
    char e[320];
    u64 jb[10];
    if (k_setjmp(jb)) {
        color(t, C_RED);
        term_printf(t, "%s\n", self->fault);
        color(t, C_BLUE);
        self->brk = false;
        return;
    }
    self->catch_buf = jb;
    bool ok = clay_run(self->clay, src, "shell", true, e, sizeof e);
    self->catch_buf = NULL;
    if (!ok) {
        // "shell:1:5: message" -> "message (column 5)"
        const char *m = e;
        int col = 0;
        if (!strncmp(m, "shell:", 6)) {
            const char *q = strchr(m + 6, ':');
            if (q) {
                col = (int)strtoll(q + 1, NULL, 10);
                const char *r = strchr(q + 1, ':');
                if (r) m = r + 2;
            }
        }
        color(t, C_RED);
        if (col) term_printf(t, "%*s^\n", col + (int)strlen(self->cwd) + 1, "");
        term_printf(t, "%s\n", m);
        color(t, C_BLUE);
    }
}

static bool is_command(const char *w) {
    for (int i = 0; commands[i]; i++)
        if (!strcmp(commands[i], w)) return true;
    return false;
}

// returns false if the line is not a plain command
bool shell_command(Term *t, const char *line) {
    char buf[512];
    strlcpy(buf, line, sizeof buf);
    char *argv[16];
    int argc = split(buf, argv, 16);
    if (!argc) return true;
    const char *cmd = argv[0];
    Task *self = g_cur;
    char path[256];

    if (!is_command(cmd)) {
        // a program name on its own: run it
        if (find_program(self->cwd, cmd, path, sizeof path)) {
            char args[160] = "";
            for (int i = 1; i < argc; i++) {
                if (i > 1) strlcat(args, " ", sizeof args);
                strlcat(args, argv[i], sizeof args);
            }
            int id = run_program(path, args, self);
            if (id) wait_child(t, id);
            return true;
        }
        return false;
    }
    if (!strcmp(cmd, "help")) {
        if (argc > 1) { extern void clay_help(const char *); clay_help(argv[1]); }
        else shell_help(t);
    } else if (!strcmp(cmd, "ls") || !strcmp(cmd, "dir")) {
        char src[300];
        snprintf(src, sizeof src, "Dir(\"%s\");", argc > 1 ? argv[1] : ".");
        run_clay(t, src);
    } else if (!strcmp(cmd, "cd")) {
        const char *p = argc > 1 ? argv[1] : "/Home";
        FsNode *d = fs_lookup(self->cwd, p);
        if (!d || !d->dir) err(t, "no such folder: %s\n", p);
        else fs_path_of(d, self->cwd, sizeof self->cwd);
    } else if (!strcmp(cmd, "pwd")) {
        term_printf(t, "%s\n", self->cwd);
    } else if (!strcmp(cmd, "cat") || !strcmp(cmd, "type")) {
        if (argc < 2) { err(t, "usage: cat file%s\n", ""); return true; }
        FsNode *f = fs_lookup(self->cwd, argv[1]);
        if (!f || f->dir) err(t, "no such file: %s\n", argv[1]);
        else {
            term_write(t, (const char *)f->data, f->size);
            if (f->size && f->data[f->size - 1] != '\n') term_puts(t, "\n");
        }
    } else if (!strcmp(cmd, "man")) {
        char name[128];
        snprintf(name, sizeof name, "/Docs/%s.txt", argc > 1 ? argv[1] : "Guide");
        FsNode *f = fs_lookup("/", name);
        if (!f) {
            // case-insensitive match is built in; also try the capitalized form
            err(t, "no guide called %s (see ls /Docs)\n", argc > 1 ? argv[1] : "Guide");
        } else {
            fs_path_of(f, path, sizeof path);
            viewer_open(path);
        }
    } else if (!strcmp(cmd, "edit")) {
        if (argc > 1) {
            fs_abspath(self->cwd, argv[1], path, sizeof path);
            edit_open(path);
        } else {
            edit_open(NULL);
        }
    } else if (!strcmp(cmd, "run")) {
        if (argc < 2) { err(t, "usage: run program [args]%s\n", ""); return true; }
        if (!find_program(self->cwd, argv[1], path, sizeof path)) { err(t, "no program called %s\n", argv[1]); return true; }
        char args[160] = "";
        for (int i = 2; i < argc; i++) {
            if (i > 2) strlcat(args, " ", sizeof args);
            strlcat(args, argv[i], sizeof args);
        }
        int id = run_program(path, args, self);
        if (id) wait_child(t, id);
    } else if (!strcmp(cmd, "rm") || !strcmp(cmd, "del")) {
        for (int i = 1; i < argc; i++)
            if (!fs_remove(self->cwd, argv[i])) err(t, "cannot remove %s\n", argv[i]);
    } else if (!strcmp(cmd, "mkdir")) {
        for (int i = 1; i < argc; i++)
            if (!fs_mkdir(self->cwd, argv[i])) err(t, "cannot make %s\n", argv[i]);
    } else if (!strcmp(cmd, "touch")) {
        for (int i = 1; i < argc; i++)
            if (!fs_lookup(self->cwd, argv[i]) && !fs_write(self->cwd, argv[i], "", 0)) err(t, "cannot make %s\n", argv[i]);
    } else if (!strcmp(cmd, "cp") || !strcmp(cmd, "mv")) {
        if (argc != 3) { err(t, "usage: %s from to\n", cmd); return true; }
        bool ok = cmd[0] == 'c' ? fs_copy(self->cwd, argv[1], argv[2]) : fs_move(self->cwd, argv[1], argv[2]);
        if (!ok) err(t, "could not do that (does %s exist?)\n", argv[1]);
    } else if (!strcmp(cmd, "cls") || !strcmp(cmd, "clear")) {
        term_clear(t);
    } else if (!strcmp(cmd, "ps")) {
        run_clay(t, "Ps;");
    } else if (!strcmp(cmd, "kill")) {
        for (int i = 1; i < argc; i++) {
            int id = (int)strtoll(argv[i], NULL, 10);
            Task *k = task_get(id);
            if (!k || k->system) err(t, "no task %s\n", argv[i]);
            else task_kill(id);
        }
    } else if (!strcmp(cmd, "mem")) {
        run_clay(t, "Mem;");
    } else if (!strcmp(cmd, "date")) {
        run_clay(t, "Date;");
    } else if (!strcmp(cmd, "reboot")) {
        run_clay(t, "Reboot;");
    } else if (!strcmp(cmd, "shutdown")) {
        run_clay(t, "Shutdown;");
    } else if (!strcmp(cmd, "term")) {
        shell_open(self->cwd);
    } else if (!strcmp(cmd, "games")) {
        games_open(0);
    } else if (!strcmp(cmd, "kbd") || !strcmp(cmd, "keyboard")) {
        if (argc > 1) {
            int i = kbd_find(argv[1]);
            if (i < 0) err(t, "no keyboard layout called %s (type kbd for the list)\n", argv[1]);
            else kbd_select(i);
            return true;
        }
        color(t, C_RED);
        term_puts(t, "Keyboard layouts (kbd code picks one, Alt+Shift swaps the last two):\n");
        for (int i = 0; i < kbd_count(); i++) {
            color(t, i == kbd_current() ? C_GREEN : C_BLUE);
            term_printf(t, "  %c %-8s %s\n", i == kbd_current() ? 0xFB : ' ', kbd_code(i), kbd_name(i));
        }
        color(t, C_BLUE);
    } else if (!strcmp(cmd, "learn") || !strcmp(cmd, "kiln")) {
        kiln_open(argc > 1 && !strcmp(argv[1], "test") ? 1 : 0);
    } else if (!strcmp(cmd, "web")) {
        if (argc > 1) {
            char url[512] = "";
            if (strchr(argv[1], '.') && argc == 2) {
                if (strncmp(argv[1], "http", 4)) strlcpy(url, "https://", sizeof url);
                strlcat(url, argv[1], sizeof url);
            } else {
                strlcpy(url, "https://lite.duckduckgo.com/lite/?q=", sizeof url);
                for (int i = 1; i < argc; i++) {
                    if (i > 1) strlcat(url, "+", sizeof url);
                    strlcat(url, argv[i], sizeof url);
                }
            }
            browser_open(url);
        } else {
            browser_open(NULL);
        }
    } else if (!strcmp(cmd, "view")) {
        if (argc < 2) { err(t, "usage: view file%s\n", ""); return true; }
        if (img_is_image_name(argv[1])) {          // pictures open in the picture viewer
            if (img_find(self->cwd, argv[1], path, sizeof path)) image_open(path);
            else err(t, "no such picture: %s\n", argv[1]);
            return true;
        }
        FsNode *f = fs_lookup(self->cwd, argv[1]);
        if (!f || f->dir) err(t, "no such file: %s\n", argv[1]);
        else {
            fs_path_of(f, path, sizeof path);
            viewer_open(path);
        }
    } else if (!strcmp(cmd, "net")) {
        term_printf(t, "network: %s\n", g_net_up ? "up" : "down");
        term_printf(t, "address: %s\n", g_net_status);
        if (g_net_up)
            term_printf(t, "gateway: %u.%u.%u.%u   dns: %u.%u.%u.%u\n", g_net_gw >> 24, (g_net_gw >> 16) & 255,
                        (g_net_gw >> 8) & 255, g_net_gw & 255, g_net_dns >> 24, (g_net_dns >> 16) & 255,
                        (g_net_dns >> 8) & 255, g_net_dns & 255);
    } else if (!strcmp(cmd, "echo")) {
        for (int i = 1; i < argc; i++) term_printf(t, "%s%s", argv[i], i + 1 < argc ? " " : "");
        term_puts(t, "\n");
    }
    return true;
}

// "ls /Games" is a command, "ls(1)" or "x = 5" is Clay
static bool looks_like_clay(const char *line) {
    const char *p = line;
    while (isalnum(*p) || *p == '_') p++;
    if (*p && *p != ' ') return true;               // "Foo(", "x=", "a[1]" ...
    for (const char *q = p; *q; q++)
        if (strchr("();={}", *q)) return true;
    return false;
}

static void execute(Term *t, char *line) {
    while (*line == ' ') line++;
    usize n = strlen(line);
    while (n && line[n - 1] == ' ') line[--n] = 0;
    if (!n) return;
    if (!looks_like_clay(line) && shell_command(t, line)) return;
    // the REPL accepts a missing final semicolon
    char *src = kmalloc(n + 3);
    strcpy(src, line);
    if (line[n - 1] != ';' && line[n - 1] != '}') strlcpy(src + n, ";", 2);
    run_clay(t, src);
    kfree(src);
}

// ------------------------------------------------------------------ Tab completion

static int cand_n;
static char cands[64][64];

static void add_cand(const char *s, const char *prefix, usize plen, char suffix) {
    if (cand_n >= 64 || strncasecmp(s, prefix, plen)) return;
    for (int i = 0; i < cand_n; i++) if (!strncmp(cands[i], s, 63)) return;
    snprintf(cands[cand_n++], 64, "%s%c", s, suffix);
    if (!suffix) cands[cand_n - 1][strlen(s)] = 0;
}

static bool complete(Term *t, char *buf, usize cap, int *len, int *pos) {
    Task *self = g_cur;
    int ws = *pos;
    while (ws > 0 && !strchr(" (\",", buf[ws - 1])) ws--;
    char word[128];
    int wl = MIN(*pos - ws, 127);
    memcpy(word, buf + ws, wl);
    word[wl] = 0;
    cand_n = 0;
    // directory part of the word
    char dir[128] = ".", *leaf = word;
    char *slash = strrchr(word, '/');
    if (slash) {
        int dl = (int)(slash - word);
        if (dl == 0) strlcpy(dir, "/", sizeof dir);
        else { memcpy(dir, word, dl); dir[dl] = 0; }
        leaf = slash + 1;
    }
    usize ll = strlen(leaf);
    bool first_word = true;
    for (int i = 0; i < ws; i++) if (buf[i] != ' ') first_word = false;
    if (first_word && !slash) {
        for (int i = 0; commands[i]; i++) add_cand(commands[i], leaf, ll, ' ');
        const char *bn;
        for (int i = 0; (bn = clay_builtin_name(i)); i++) add_cand(bn, leaf, ll, 0);
    }
    FsNode *d = fs_lookup(self->cwd, dir);
    if (d && d->dir)
        for (FsNode *c = d->child; c; c = c->next) add_cand(c->name, leaf, ll, c->dir ? '/' : (first_word ? ' ' : 0));
    if (first_word && !slash) {
        static const char *pdirs[] = { "/Apps", "/Games", "/Demos" };
        for (int k = 0; k < 3; k++) {
            FsNode *pd = fs_lookup("/", pdirs[k]);
            for (FsNode *c = pd ? pd->child : NULL; c; c = c->next) {
                if (!str_ends_with(c->name, ".cl")) continue;
                char nm[64];
                strlcpy(nm, c->name, sizeof nm);
                nm[strlen(nm) - 3] = 0;
                add_cand(nm, leaf, ll, ' ');
            }
        }
    }
    if (!cand_n) return false;
    // common prefix
    char common[64];
    strlcpy(common, cands[0], sizeof common);
    for (int i = 1; i < cand_n; i++) {
        int k = 0;
        while (common[k] && tolower(common[k]) == tolower(cands[i][k])) k++;
        common[k] = 0;
    }
    if (strlen(common) > ll) {
        int add = (int)strlen(common) - (int)ll;
        if (*len + add >= (int)cap) return false;
        memmove(buf + *pos + add, buf + *pos, *len - *pos);
        // replace the leaf (keeps the user's case only if it already matched exactly)
        memcpy(buf + *pos - ll, common, strlen(common));
        *len += add;
        *pos += add;
        buf[*len] = 0;
        return false;
    }
    if (cand_n == 1) return false;
    term_puts(t, "\n");
    color(t, C_DKGRAY);
    for (int i = 0; i < cand_n; i++) term_printf(t, "%s  ", cands[i]);
    color(t, C_BLUE);
    term_puts(t, "\n");
    return true;
}

// ------------------------------------------------------------------ task

static bool first_shell = true;
static int shell_count;

typedef struct {
    char cwd[192];
    Window *join;
} ShellArgs;

static void banner(Term *t) {
    static const char *art[4] = {
        "       \xDC\xDB\xDC",
        "     \xDC\xDB\xDB\xDB\xDB\xDB\xDC",
        "   \xDC\xDB\xDB\xDB\xDB\xDB\xDB\xDB\xDB\xDB\xDC",
        " \xDC\xDB\xDB\xDB\xDB\xDB\xDB\xDB\xDB\xDB\xDB\xDB\xDB\xDB\xDC",
    };
    static const int artc[4] = { C_YELLOW, C_ORANGE, 130, C_RED };
    static const char *side[4] = {
        "  ZIGGURAT " OS_VERSION "  x86-64  ring 0  no rules",
        "  terminal = Clay compiler = shell",
        "  help  learn  man clay  games",
        "  Ctrl+T new tab   Alt+1..4 desktop tabs",
    };
    static const int sidec[4] = { C_RED, C_PURPLE, C_BLUE, C_GREEN };
    for (int i = 0; i < 4; i++) {
        color(t, artc[i]);
        term_printf(t, "%-17s", art[i]);
        color(t, sidec[i]);
        term_printf(t, "%s\n", side[i]);
    }
    color(t, C_DKGRAY);
    term_puts(t, "try: ");
    color(t, C_GREEN);
    term_puts(t, "Print(\"%d\\n\", 6*7);  Disc(160, 120, 60, ORANGE);  snake\n");
    color(t, C_BLUE);
}

static void open_tab(Term *t) {
    shell_open_tab(g_cur->cwd, t->win);
}

void shell_task(void *arg) {
    Task *self = g_cur;
    self->is_shell = true;
    ShellArgs a = *(ShellArgs *)arg;
    kfree(arg);
    strlcpy(self->cwd, a.cwd, sizeof self->cwd);
    Window *w = win_create(self, "Terminal", -1, -1, 70 * 8 + 4, 40 * 8 + 4, WF_RESIZABLE);
    if (!w) return;
    snprintf(w->tab_name, sizeof w->tab_name, "Term %d", ++shell_count);
    Term *t = term_create(w);
    self->term = t;
    self->own_term = true;
    self->clay = clay_new();
    term_complete = complete;
    term_on_ctrl_t = open_tab;
    if (a.join && win_valid(a.join)) win_tab_join(a.join, w);
    else win_focus(w);

    banner(t);
    if (first_shell) {
        first_shell = false;
        FsNode *s = fs_lookup("/", "/Home/Startup.cl");
        if (s && !s->dir) {
            char e[256];
            u64 jb[10];
            if (!k_setjmp(jb)) {
                self->catch_buf = jb;
                if (!clay_run_file(self->clay, "/Home/Startup.cl", e, sizeof e)) err(t, "Startup.cl: %s\n", e);
            } else {
                err(t, "Startup.cl stopped: %s\n", self->fault);
            }
            self->catch_buf = NULL;
        }
    }

    char line[512], prompt[220];
    for (;;) {
        prompt_str(self, prompt, sizeof prompt);
        color(t, C_BLUE);
        t->prompt_fg = C_PURPLE;
        if (!term_readline(t, prompt, line, sizeof line, true)) continue;
        self->brk = false;
        execute(t, line);
    }
}

void shell_open_tab(const char *cwd, Window *join) {
    ShellArgs *a = kmalloc_sys(sizeof *a);
    strlcpy(a->cwd, cwd ? cwd : "/Home", sizeof a->cwd);
    a->join = join;
    Task *t = task_create("Terminal", shell_task, a, NULL, 1024 * 1024);
    if (t) heap_set_owner(a, t->id);
}

void shell_open(const char *cwd) { shell_open_tab(cwd, NULL); }
