// bios.c - the power-on screen (memory count, CPU, drives, video) and the
// blue setup utility behind DEL / F2. Settings live in /Sys/Bios.cfg.
#include "kernel.h"

Settings g_settings = { false, true, true, true, 2, 2, 0 };
static const Settings defaults = { false, true, true, true, 2, 2, 0 };

static u8 frame[SCR_W * SCR_H];
static Canvas scr = { frame, SCR_W, SCR_H, 0, 0, SCR_W, SCR_H, false };

#define CFG "/Sys/Bios.cfg"

// ------------------------------------------------------------------ settings file

static int cfg_int(const char *text, const char *key, int def) {
    usize kl = strlen(key);
    for (const char *p = text; p && *p;) {
        if (!strncmp(p, key, kl) && p[kl] == '=') return (int)strtoll(p + kl + 1, NULL, 10);
        p = strchr(p, '\n');
        if (p) p++;
    }
    return def;
}

// key=word, for the keyboard layout codes
static void cfg_str(const char *text, const char *key, char *out, usize cap) {
    usize kl = strlen(key);
    out[0] = 0;
    for (const char *p = text; p && *p;) {
        if (!strncmp(p, key, kl) && p[kl] == '=') {
            const char *v = p + kl + 1;
            usize n = 0;
            while (v[n] && v[n] != '\n' && v[n] != '\r' && n + 1 < cap) { out[n] = v[n]; n++; }
            out[n] = 0;
            return;
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
}

void settings_load(void) {
    g_settings = defaults;
    FsNode *f = fs_lookup("/", CFG);
    if (!f || f->dir) return;
    const char *t = (const char *)f->data;
    g_settings.fast_boot = cfg_int(t, "fast_boot", defaults.fast_boot) != 0;
    g_settings.boot_beep = cfg_int(t, "boot_beep", defaults.boot_beep) != 0;
    g_settings.ticker = cfg_int(t, "ticker", defaults.ticker) != 0;
    g_settings.clock24 = cfg_int(t, "clock24", defaults.clock24) != 0;
    g_settings.startup = CLAMP(cfg_int(t, "startup", defaults.startup), 0, 2);
    g_settings.mouse_speed = CLAMP(cfg_int(t, "mouse_speed", defaults.mouse_speed), 1, 4);
    g_settings.desk_color = CLAMP(cfg_int(t, "desk_color", defaults.desk_color), 0, 3);
    char code[16];
    cfg_str(t, "keyboard", code, sizeof code);
    g_settings.kbd = MAX(0, kbd_find(code));
    cfg_str(t, "keyboard_prev", code, sizeof code);
    g_settings.kbd_prev = MAX(0, kbd_find(code));
}

bool settings_save(void) {
    char buf[512];
    int n = snprintf(buf, sizeof buf,
                     "# Ziggurat BIOS settings (also editable from BIOS setup: DEL at boot)\n"
                     "fast_boot=%d\nboot_beep=%d\nticker=%d\nclock24=%d\nstartup=%d\nmouse_speed=%d\ndesk_color=%d\n"
                     "keyboard=%s\nkeyboard_prev=%s\n",
                     g_settings.fast_boot, g_settings.boot_beep, g_settings.ticker, g_settings.clock24,
                     g_settings.startup, g_settings.mouse_speed, g_settings.desk_color,
                     kbd_code(g_settings.kbd), kbd_code(g_settings.kbd_prev));
    fs_mkdir("/", "/Sys");
    bool ok = fs_write("/", CFG, buf, (u32)n) != NULL;
    if (ok) fs_sync();
    return ok;
}

// ------------------------------------------------------------------ helpers

static void present(void) { gfx_present(frame); }

static int line_y(int row) { return row * 10 + 8; }

static void put(int col, int row, const char *s, int fg) {
    g_text(&scr, col * 8, line_y(row), s, fg, -1);
}

static void putf(int col, int row, int fg, const char *fmt, ...) {
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    put(col, row, buf, fg);
}

static void clear_row(int row) {
    g_rect(&scr, 0, line_y(row), SCR_W, 10, C_BLACK);
}

static bool want_setup;

static bool wait_ms(u64 ms) {
    // returns false if Esc/Enter (or DEL/F2) asked to stop waiting
    u64 end = g_ticks + ms;
    while (g_ticks < end) {
        Event e;
        while (input_poll(&e)) {
            if (e.type != EV_KEY) continue;
            if (e.key == KEY_DEL || e.key == KEY_F2) {
                want_setup = true;
                return false;
            }
            if (e.key == KEY_ESC || e.key == KEY_ENTER) return false;
        }
        __asm__ volatile("sti; hlt");
    }
    return true;
}

// ------------------------------------------------------------------ setup utility

typedef struct {
    const char *name;
    const char *help;
} SetupItem;

static const SetupItem items[] = {
    { "Fast Boot", "Skips the memory count and shortens the wait on this screen." },
    { "POST Beep", "Beeps the PC speaker once when the machine starts." },
    { "Desktop Ticker", "The scrolling line of tips and oracle words at the bottom of the screen." },
    { "Clock Format", "24 hour or 12 hour clock in the status bar." },
    { "Startup Programs", "What opens after boot: a terminal, the game menu, or both." },
    { "PS/2 Mouse Speed", "Pointer speed for real or VirtualBox PS/2 mice (QEMU uses an absolute pointer)." },
    { "Desktop Color", "Paper behind the windows." },
    { "Keyboard Layout", "The language of your keyboard. Alt+Shift switches between the last two." },
    { NULL, NULL },
    { "Load Setup Defaults", "Puts every setting back the way it came." },
    { "Save & Exit Setup", "Writes the settings to /Sys/Bios.cfg and boots. (F10)" },
    { "Exit Without Saving", "Boots with the settings as they were. (Esc)" },
};
#define NITEMS ((int)(sizeof items / sizeof items[0]))

static const char *value_of(int i, Settings *s) {
    static char buf[32];
    static const char *startup[3] = { "Terminal", "Game menu", "Both" };
    static const char *desk[4] = { "White", "Teal", "Gray", "Black" };
    switch (i) {
    case 0: return s->fast_boot ? "Enabled" : "Disabled";
    case 1: return s->boot_beep ? "Enabled" : "Disabled";
    case 2: return s->ticker ? "Enabled" : "Disabled";
    case 3: return s->clock24 ? "24 Hour" : "12 Hour";
    case 4: return startup[s->startup];
    case 5: snprintf(buf, sizeof buf, "%d", s->mouse_speed); return buf;
    case 6: return desk[s->desk_color];
    case 7: snprintf(buf, sizeof buf, "%s", kbd_name(s->kbd)); return buf;
    }
    return "";
}

static void change(int i, Settings *s, int dir) {
    switch (i) {
    case 0: s->fast_boot = !s->fast_boot; break;
    case 1: s->boot_beep = !s->boot_beep; break;
    case 2: s->ticker = !s->ticker; break;
    case 3: s->clock24 = !s->clock24; break;
    case 4: s->startup = (s->startup + dir + 3) % 3; break;
    case 5: s->mouse_speed = (s->mouse_speed - 1 + dir + 4) % 4 + 1; break;
    case 6: s->desk_color = (s->desk_color + dir + 4) % 4; break;
    case 7: s->kbd_prev = s->kbd; s->kbd = (s->kbd + dir + kbd_count()) % kbd_count(); break;
    }
}

static void draw_setup(Settings *s, int sel, const char *msg) {
    int bg = C_BLUE, fg = C_LTGRAY;
    g_clear(&scr, bg);
    // title
    g_rect(&scr, 0, 8, SCR_W, 12, C_CYAN);
    const char *title = "Ziggurat BIOS Setup Utility";
    g_text(&scr, SCR_W / 2 - (int)strlen(title) * 4, 10, title, C_WHITE, -1);
    // double frame
    int x0 = 16, y0 = 28, x1 = SCR_W - 16, y1 = 400;
    g_box(&scr, x0, y0, x1 - x0, y1 - y0, fg);
    g_box(&scr, x0 + 3, y0 + 3, x1 - x0 - 6, y1 - y0 - 6, fg);
    g_vline(&scr, 400, y0 + 3, y1 - 4, fg);
    g_vline(&scr, 403, y0 + 3, y1 - 4, fg);
    // items
    for (int i = 0; i < NITEMS; i++) {
        int y = y0 + 14 + i * 16;
        if (!items[i].name) {
            g_hline(&scr, x0 + 12, 388, y + 4, C_DKGRAY);
            continue;
        }
        bool hot = i == sel;
        if (hot) g_rect(&scr, x0 + 10, y - 3, 400 - x0 - 16, 14, C_RED);
        g_text(&scr, x0 + 16, y, items[i].name, hot ? C_WHITE : (i < 7 ? C_YELLOW : C_WHITE), -1);
        if (i < 7) {
            char v[24];
            snprintf(v, sizeof v, "[%s]", value_of(i, s));
            g_text(&scr, 240, y, v, hot ? C_YELLOW : C_WHITE, -1);
        }
    }
    // right side: help + system info
    g_text(&scr, 416, y0 + 14, "Item Help", C_YELLOW, -1);
    g_hline(&scr, 412, x1 - 8, y0 + 26, C_DKGRAY);
    if (items[sel].help) {
        // word wrap into 26 columns
        const char *p = items[sel].help;
        int y = y0 + 34;
        while (*p) {
            int n = (int)strlen(p);
            if (n > 26) {
                n = 26;
                while (n > 0 && p[n] != ' ') n--;
                if (!n) n = 26;
            }
            g_textn(&scr, 416, y, p, n, C_WHITE, -1);
            y += 10;
            p += n;
            while (*p == ' ') p++;
        }
    }
    DateTime dt;
    rtc_now(&dt);
    char cpu[64];
    cpu_brand(cpu, sizeof cpu);
    char line[64];
    g_text(&scr, 416, 250, "System", C_YELLOW, -1);
    g_hline(&scr, 412, x1 - 8, 262, C_DKGRAY);
    g_textn(&scr, 416, 270, cpu, 26, C_WHITE, -1);
    snprintf(line, sizeof line, "RAM   %llu MB", g_ram_bytes >> 20);
    g_text(&scr, 416, 282, line, C_WHITE, -1);
    snprintf(line, sizeof line, "Date  %04d-%02d-%02d", dt.year, dt.month, dt.day);
    g_text(&scr, 416, 294, line, C_WHITE, -1);
    snprintf(line, sizeof line, "Time  %02d:%02d:%02d", dt.hour, dt.min, dt.sec);
    g_text(&scr, 416, 306, line, C_WHITE, -1);
    snprintf(line, sizeof line, "Disk  %s", g_fs_live ? "live CD (RAM)" : g_fs_disk ? "ZigFS on IDE" : "none");
    g_text(&scr, 416, 318, line, C_WHITE, -1);
    g_logo(&scr, 470, 340, 3);
    // key help
    g_rect(&scr, 0, 410, SCR_W, 60, bg);
    g_text(&scr, 24, 412, "\x18\x19 : Select Item     Enter/+/- : Change     F10 : Save & Exit", C_WHITE, -1);
    g_text(&scr, 24, 424, "Esc : Exit Without Saving     F9 : Load Defaults", C_WHITE, -1);
    if (msg) {
        g_rect(&scr, 120, 446, 400, 16, C_RED);
        g_text(&scr, 320 - (int)strlen(msg) * 4, 450, msg, C_YELLOW, -1);
    }
    present();
}

static void setup(void) {
    Settings s = g_settings;
    int sel = 0;
    const char *msg = NULL;
    u64 last = 0;
    draw_setup(&s, sel, msg);
    for (;;) {
        Event e;
        bool any = false;
        while (input_poll(&e)) {
            if (e.type != EV_KEY) continue;
            any = true;
            msg = NULL;
            int k = e.key;
            if (k == KEY_UP) { do sel = (sel + NITEMS - 1) % NITEMS; while (!items[sel].name); }
            else if (k == KEY_DOWN) { do sel = (sel + 1) % NITEMS; while (!items[sel].name); }
            else if (k == KEY_F10) { sel = 10; k = KEY_ENTER; }
            else if (k == KEY_F9) { s = defaults; msg = "Defaults loaded"; }
            else if (k == KEY_ESC) return;
            if (k == KEY_ENTER || k == ' ' || k == '+' || k == '-' || k == KEY_RIGHT || k == KEY_LEFT) {
                int dir = (k == '-' || k == KEY_LEFT) ? -1 : 1;
                if (sel < 8) change(sel, &s, dir);
                else if (sel == 9 && (k == KEY_ENTER || k == ' ')) { s = defaults; msg = "Defaults loaded"; }
                else if (sel == 10 && (k == KEY_ENTER || k == ' ')) {
                    g_settings = s;
                    msg = settings_save() ? (g_fs_live ? "Saved in memory (live CD)" : "Saved to /Sys/Bios.cfg")
                                          : "Could not save";
                    draw_setup(&s, sel, msg);
                    sound_beep(1200, 60);
                    wait_ms(700);
                    return;
                } else if (sel == 11 && (k == KEY_ENTER || k == ' ')) {
                    return;
                }
            }
        }
        if (any || g_ticks - last > 1000) {
            last = g_ticks;
            draw_setup(&s, sel, msg);
        }
        __asm__ volatile("sti; hlt");
    }
}

// ------------------------------------------------------------------ POST

static void drive_line(int row, const char *label, int ch, int slave) {
    char model[48];
    u32 sectors = 0;
    int type = ata_probe(ch, slave, model, sizeof model, &sectors);
    putf(2, row, C_LTGRAY, "%-18s:", label);
    if (type == 1) putf(22, row, C_WHITE, "%s  (%u MB)", model[0] ? model : "Hard Disk", sectors / 2048);
    else if (type == 2) putf(22, row, C_WHITE, "%s  [ATAPI CD-ROM]", model[0] ? model : "CD-ROM");
    else put(22, row, "None", C_DKGRAY);
}

static int count_files(FsNode *n) {
    int c = 0;
    for (FsNode *k = n->child; k; k = k->next) c += k->dir ? count_files(k) : 1;
    return c;
}

void bios_post(BootInfo *bi) {
    settings_load();
    g_clear(&scr, C_BLACK);
    // logo block in the top right, where these screens always have one
    g_logo(&scr, SCR_W - 16 * 4 - 24, 2, 4);
    g_text(&scr, SCR_W - 8 * 9 - 20, 52, "ZIGGURAT", C_YELLOW, -1);
    put(1, 0, "Ziggurat Modular BIOS v1.0, Ring-0 Edition", C_WHITE);
    put(1, 1, "Copyright (C) 2026, The Ziggurat Project", C_LTGRAY);
    put(1, 3, "ZIGGURAT X64 PC BUILD 1213", C_LTGRAY);
    char cpu[64];
    cpu_brand(cpu, sizeof cpu);
    putf(1, 5, C_LTGRAY, "Main Processor : %s", cpu);
    put(1, 6, "Memory Testing : ", C_LTGRAY);
    present();
    if (g_settings.boot_beep) sound_beep(990, 110);
    u64 kb = g_ram_bytes >> 10;
    bool skip = false;
    if (!g_settings.fast_boot) {
        // counts up for about a second however fast the screen is
        u64 t0 = g_ticks;
        while (!skip && g_ticks - t0 < 900) {
            u64 m = kb * (g_ticks - t0) / 900;
            clear_row(6);
            putf(1, 6, C_LTGRAY, "Memory Testing : %lluK", m);
            present();
            skip = !wait_ms(16);
        }
    }
    clear_row(6);
    putf(1, 6, C_LTGRAY, "Memory Testing : %lluK OK", kb);
    put(1, 8, "Video Adapter  : VESA BIOS Extensions linear framebuffer", C_LTGRAY);
    putf(1, 9, C_LTGRAY, "Video Mode     : %ux%u, 32 bpp  -> 640x480, 256 colors, x%u",
         bi->width, bi->height, MIN(bi->width / SCR_W, bi->height / SCR_H));
    putf(1, 10, C_LTGRAY, "Pointing Device: %s", g_mouse_absolute ? "VMware absolute pointer (no grab needed)" : "PS/2 mouse");
    put(1, 11, "Sound          : PC speaker on PIT channel 2", C_LTGRAY);
    present();
    put(1, 13, "Detecting IDE drives ...", C_WHITE);
    present();
    drive_line(14, "Primary Master", 0, 0);
    drive_line(15, "Primary Slave", 0, 1);
    drive_line(16, "Secondary Master", 1, 0);
    drive_line(17, "Secondary Slave", 1, 1);
    present();
    int files = count_files(fs_root());
    if (g_fs_live) putf(1, 19, C_YELLOW, "File System    : ZigFS live from CD, %d files (changes stay in RAM)", files);
    else if (g_fs_disk) putf(1, 19, C_LTGREEN, "File System    : ZigFS on IDE disk, %d files", files);
    else putf(1, 19, C_LTRED, "File System    : none found, starting empty");
    // the classic table at the bottom
    int ty = line_y(22);
    g_box(&scr, 8, ty, SCR_W - 16, 42, C_LTGRAY);
    g_vline(&scr, SCR_W / 2, ty, ty + 41, C_LTGRAY);
    char t[64];
    snprintf(t, sizeof t, "CPU Type   : x86-64 long mode");
    g_text(&scr, 16, ty + 6, t, C_LTGRAY, -1);
    snprintf(t, sizeof t, "Base Memory: 640K");
    g_text(&scr, 16, ty + 18, t, C_LTGRAY, -1);
    snprintf(t, sizeof t, "Extended   : %lluK", kb > 1024 ? kb - 1024 : kb);
    g_text(&scr, 16, ty + 30, t, C_LTGRAY, -1);
    g_text(&scr, SCR_W / 2 + 8, ty + 6, "Boot From  : Ziggurat disk", C_LTGRAY, -1);
    g_text(&scr, SCR_W / 2 + 8, ty + 18, "Kernel     : ring 0, 1 address space", C_LTGRAY, -1);
    g_text(&scr, SCR_W / 2 + 8, ty + 30, "Language   : Clay (JIT to x86-64)", C_LTGRAY, -1);
    present();
    // wait for DEL / F2
    u64 wait = g_settings.fast_boot ? 700 : 2200;
    u64 end = g_ticks + wait;
    bool enter_setup = want_setup;
    while (g_ticks < end && !skip) {
        int left = (int)(end - g_ticks);
        int row = 44;
        g_rect(&scr, 0, line_y(row), SCR_W, 22, C_BLACK);
        g_text(&scr, 8, line_y(row), "Press DEL or F2 to enter SETUP, Esc to boot now", C_WHITE, -1);
        int bw = (SCR_W - 16) * left / (int)wait;
        g_rect(&scr, 8, line_y(row) + 12, bw, 4, C_BLUE);
        present();
        Event e;
        while (input_poll(&e)) {
            if (e.type != EV_KEY) continue;
            if (e.key == KEY_DEL || e.key == KEY_F2) { enter_setup = true; break; }
            if (e.key == KEY_ESC || e.key == KEY_ENTER) skip = true;
        }
        if (enter_setup) break;
        __asm__ volatile("sti; hlt");
    }
    if (enter_setup) setup();
    // drop anything typed during the BIOS screen
    Event e;
    while (input_poll(&e)) {}
}
