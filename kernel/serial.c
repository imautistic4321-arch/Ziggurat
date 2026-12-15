// serial.c - COM1: kernel log out, and keystrokes in (VT100 escapes for
// arrows and function keys), so the OS can be driven from a script.
#include "kernel.h"

#define COM1 0x3F8

static bool serial_ok;

void serial_init(void) {
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x01);       // 115200 baud
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);       // 8N1
    outb(COM1 + 2, 0xC7);
    outb(COM1 + 4, 0x1E);       // loopback test
    outb(COM1 + 0, 0xAE);
    serial_ok = inb(COM1 + 0) == 0xAE || inb(COM1 + 5) != 0xFF;
    outb(COM1 + 4, 0x0F);
}

static void serial_putc(char c) {
    for (int i = 0; i < 100000 && !(inb(COM1 + 5) & 0x20); i++) {}
    outb(COM1, c);
}

void serial_write(const char *s, usize n) {
    if (!serial_ok) return;
    for (usize i = 0; i < n; i++) {
        if (s[i] == '\n') serial_putc('\r');
        serial_putc(s[i]);
    }
}

void klog(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf - 1, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof buf - 2) n = sizeof buf - 2;
    buf[n++] = '\n';
    char stamp[32];                  // seconds since boot, to see where time goes
    int sn = snprintf(stamp, sizeof stamp, "[zig] %llu.%03llu ", g_ticks / 1000, g_ticks % 1000);
    serial_write(stamp, sn);
    serial_write(buf, n);
    klog_keep(buf);
}

// ---- serial input -> key events ----

static int esc_state;          // 0 none, 1 got ESC, 2 in CSI, 3 got ESC O
static char esc_buf[8];
static int esc_len;
static u64 esc_time;
static bool last_cr;

static u8 csi_mods(void) {
    char *semi = NULL;
    for (int i = 0; i < esc_len; i++) if (esc_buf[i] == ';') semi = &esc_buf[i];
    if (!semi) return 0;
    int m = semi[1] - '0' - 1;
    u8 r = 0;
    if (m & 1) r |= MOD_SHIFT;
    if (m & 2) r |= MOD_ALT;
    if (m & 4) r |= MOD_CTRL;
    return r;
}

static void csi_final(char f) {
    u8 mods = csi_mods();
    int num = 0;
    for (int i = 0; i < esc_len && isdigit(esc_buf[i]); i++) num = num * 10 + esc_buf[i] - '0';
    u16 k = 0;
    switch (f) {
    case 'A': k = KEY_UP; break;
    case 'B': k = KEY_DOWN; break;
    case 'C': k = KEY_RIGHT; break;
    case 'D': k = KEY_LEFT; break;
    case 'H': k = KEY_HOME; break;
    case 'F': k = KEY_END; break;
    case 'Z': k = KEY_TAB; mods |= MOD_SHIFT; break;
    case '~':
        switch (num) {
        case 1: case 7: k = KEY_HOME; break;
        case 2: k = KEY_INS; break;
        case 3: k = KEY_DEL; break;
        case 4: case 8: k = KEY_END; break;
        case 5: k = KEY_PGUP; break;
        case 6: k = KEY_PGDN; break;
        case 15: k = KEY_F5; break;
        case 17: k = KEY_F6; break;
        case 18: k = KEY_F7; break;
        case 19: k = KEY_F8; break;
        case 20: k = KEY_F9; break;
        case 21: k = KEY_F10; break;
        case 23: k = KEY_F11; break;
        case 24: k = KEY_F12; break;
        }
        break;
    }
    if (k) key_inject(k, mods);
}

static void serial_byte(u8 b) {
    if (esc_state == 1) {
        if (b == '[') { esc_state = 2; esc_len = 0; return; }
        if (b == 'O') { esc_state = 3; return; }
        esc_state = 0;
        if (b >= 'a' && b <= 'z') { key_inject(b, MOD_ALT); return; }
        key_inject(KEY_ESC, 0);
        if (b == 27) return;
    } else if (esc_state == 2) {
        if (isdigit(b) || b == ';') {
            if (esc_len < 7) esc_buf[esc_len++] = b;
            return;
        }
        esc_state = 0;
        csi_final(b);
        return;
    } else if (esc_state == 3) {
        esc_state = 0;
        if (b >= 'P' && b <= 'S') key_inject(KEY_F1 + (b - 'P'), 0);
        else if (b == 'H') key_inject(KEY_HOME, 0);
        else if (b == 'F') key_inject(KEY_END, 0);
        return;
    }
    if (b == 27) { esc_state = 1; esc_time = g_ticks; return; }
    bool was_cr = last_cr;
    last_cr = b == '\r';
    if (b == '\n' && was_cr) return;
    if (b == '\r' || b == '\n') key_inject(KEY_ENTER, 0);
    else if (b == 127 || b == 8) key_inject(KEY_BKSP, 0);
    else if (b == '\t') key_inject(KEY_TAB, 0);
    else if (b < 32) key_inject('a' + b - 1, MOD_CTRL);
    else if (b < 127) key_inject(b, 0);
}

void serial_poll(void) {
    if (!serial_ok) return;
    for (int i = 0; i < 64 && (inb(COM1 + 5) & 1); i++) serial_byte(inb(COM1));
    if (esc_state == 1 && g_ticks - esc_time > 40) {
        esc_state = 0;
        key_inject(KEY_ESC, 0);
    }
}
