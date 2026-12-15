// kbd.c - keyboard layouts. A layout turns a key's position (its scancode) into a
// character, on four levels: plain, Shift, AltGr (right Alt) and Shift+AltGr.
// Dead keys wait for the next letter: ^ then e types e with a circumflex.
// The tables come from kbdgen.py; characters are CP437, the font's code page.
//
// Alt+Shift switches between the last two layouts, the keyboard indicator at the
// top of the screen lists them all, and `kbd` in a terminal or Keyboard("se") in
// Clay picks one. The choice is kept in /Sys/Bios.cfg.
#include "kernel.h"

typedef struct {
    const char *code, *name;
    const u8 (*map)[128];
    const u8 *caps;
    bool altgr;
} KbdLayout;

#include "kbd_layouts.inc"

volatile int g_kbd_switch;          // set by the keyboard interrupt on Alt+Shift
static int dead;                    // a dead key waiting for its letter (1..5)

int kbd_count(void) { return COUNT(layouts); }
const char *kbd_code(int i) { return layouts[CLAMP(i, 0, COUNT(layouts) - 1)].code; }
const char *kbd_name(int i) { return layouts[CLAMP(i, 0, COUNT(layouts) - 1)].name; }
int kbd_current(void) { return CLAMP(g_settings.kbd, 0, COUNT(layouts) - 1); }
bool kbd_altgr_layout(void) { return layouts[kbd_current()].altgr; }

int kbd_find(const char *code) {
    if (!code) return -1;
    for (int i = 0; i < COUNT(layouts); i++)
        if (!strcasecmp(layouts[i].code, code)) return i;
    // a few other names people use
    static const struct { const char *alias, *code; } more[] = {
        { "en", "us" }, { "gb", "uk" }, { "sv", "se" }, { "fi", "se" }, { "nb", "no" }, { "da", "dk" },
        { "ger", "de" }, { "swe", "se" }, { "nor", "no" }, { "esp", "es" }, { "fra", "fr" }, { "ita", "it" },
    };
    for (int i = 0; i < COUNT(more); i++)
        if (!strcasecmp(more[i].alias, code)) return kbd_find(more[i].code);
    return -1;
}

// switch layouts (call from a task, not from the interrupt: it saves the settings)
void kbd_select(int i) {
    i = CLAMP(i, 0, COUNT(layouts) - 1);
    if (i != g_settings.kbd) g_settings.kbd_prev = g_settings.kbd;
    g_settings.kbd = i;
    dead = 0;
    settings_save();
    char msg[64];
    snprintf(msg, sizeof msg, "Keyboard: %s (%s)", layouts[i].name, layouts[i].code);
    wm_toast(msg);
}

void kbd_toggle(void) {
    int p = CLAMP(g_settings.kbd_prev, 0, COUNT(layouts) - 1);
    if (p == g_settings.kbd) p = (g_settings.kbd + 1) % COUNT(layouts);
    kbd_select(p);
}

// the plain character of a key, for shortcuts like Ctrl+S (letters move with the layout)
u8 kbd_plain(u8 sc) {
    u8 c = layouts[kbd_current()].map[0][sc & 127];
    return c >= 'a' && c <= 'z' ? c : 0;
}

static u8 accent_char(int d) {
    static const u8 ch[6] = { 0, '\'', '`', '^', '"', '~' };
    return ch[CLAMP(d, 0, 5)];
}

static u8 compose(int d, u8 c) {
    static const char *from[6] = { "", "aeiouE", "aeiou", "aeiou", "aeiouyAOU", "nN" };
    static const u8 to[6][9] = {
        { 0 },
        { 0xA0, 0x82, 0xA1, 0xA2, 0xA3, 0x90 },
        { 0x85, 0x8A, 0x8D, 0x95, 0x97 },
        { 0x83, 0x88, 0x8C, 0x93, 0x96 },
        { 0x84, 0x89, 0x8B, 0x94, 0x81, 0x98, 0x8E, 0x99, 0x9A },
        { 0xA4, 0xA5 },
    };
    const char *f = strchr(from[d], c);
    return f && c ? to[d][f - from[d]] : 0;
}

// what a key press types: up to two characters in out (a dead key that met a letter
// it can't go on gives the accent, then the letter)
int kbd_translate(u8 sc, bool shift, bool altgr, bool caps, u8 *out) {
    const KbdLayout *L = &layouts[kbd_current()];
    sc &= 127;
    int lv = (altgr ? 2 : 0) + (shift ? 1 : 0);
    u8 c = L->map[lv][sc];
    if (!c && altgr) c = 0;                         // nothing on that AltGr level
    if (caps && L->caps[sc] && !altgr) c = L->map[shift ? 0 : 1][sc];
    if (!c) return 0;
    if (c >= 1 && c <= 5) {                         // a dead key
        if (dead) {                                 // twice: the accent itself
            out[0] = accent_char(dead);
            dead = 0;
            return 1;
        }
        dead = c;
        return 0;
    }
    if (dead) {
        int d = dead;
        dead = 0;
        u8 m = compose(d, c);
        if (m) { out[0] = m; return 1; }
        out[0] = accent_char(d);
        out[1] = c;
        return 2;
    }
    out[0] = c;
    return 1;
}

// space after a dead key types the accent; other keys just drop it
int kbd_dead_space(u8 *out) {
    if (!dead) return 0;
    out[0] = accent_char(dead);
    dead = 0;
    return 1;
}
void kbd_dead_clear(void) { dead = 0; }
