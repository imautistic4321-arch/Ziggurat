// input.c - PS/2 keyboard and mouse. In QEMU/VMware the mouse also speaks the
// VMware "absolute pointer" protocol, so the pointer follows the host mouse
// without grabbing it.
#include "kernel.h"

#define QSIZE 512

static Event queue[QSIZE];
static volatile int qh, qt;

volatile u8 g_keydown[KEY_COUNT];
volatile int g_mouse_x = SCR_W / 2, g_mouse_y = SCR_H / 2, g_mouse_btn;
bool g_mouse_absolute;

static bool e0, caps, altgr;
// Alt+Shift on its own (no other key in between) switches the keyboard layout
static bool combo, combo_spoiled;

static const char lower_map[128] = {
    0, 27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', 8, 9,
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', 10, 0, 'a', 's',
    'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\', 'z', 'x', 'c', 'v',
    'b', 'n', 'm', ',', '.', '/', 0, '*', 0, ' ', 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, '7', '8', '9', '-', '4', '5', '6', '+', '1',
    '2', '3', '0', '.', 0, 0, 0, 0, 0,
};

static const char upper_map[128] = {
    0, 27, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', 8, 9,
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', 10, 0, 'A', 'S',
    'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0, '|', 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', '<', '>', '?', 0, '*', 0, ' ', 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, '7', '8', '9', '-', '4', '5', '6', '+', '1',
    '2', '3', '0', '.', 0, 0, 0, 0, 0,
};

void input_push(const Event *e) {
    u64 fl = irq_save();
    // collapse consecutive moves so a busy system does not fall behind
    if (e->type == EV_MMOVE && qh != qt) {
        int last = (qh + QSIZE - 1) % QSIZE;
        if (queue[last].type == EV_MMOVE) {
            queue[last] = *e;
            irq_restore(fl);
            return;
        }
    }
    int n = (qh + 1) % QSIZE;
    if (n != qt) {
        queue[qh] = *e;
        qh = n;
    } else {
        static int warned;
        if (!warned++) klog("input queue full");
    }
    irq_restore(fl);
}

bool input_poll(Event *e) {
    u64 fl = irq_save();
    bool ok = qt != qh;
    if (ok) {
        *e = queue[qt];
        qt = (qt + 1) % QSIZE;
    }
    irq_restore(fl);
    return ok;
}

u8 input_mods(void) {
    return (g_keydown[KEY_SHIFT] ? MOD_SHIFT : 0) | (g_keydown[KEY_CTRL] ? MOD_CTRL : 0) |
           (g_keydown[KEY_ALT] ? MOD_ALT : 0);
}

static void push_key(u16 key, u8 mods, bool down) {
    Event e = { down ? EV_KEY : EV_KEYUP, mods, key, 0, 0, 0 };
    input_push(&e);
}

void key_inject(u16 key, u8 mods) {
    push_key(key, mods, true);
}

static int base_key(u8 sc) {
    char c = lower_map[sc];
    return c ? c : 0;
}

static void combo_mod(bool down) {
    bool both = g_keydown[KEY_SHIFT] && g_keydown[KEY_ALT];
    if (down && both) { combo = true; combo_spoiled = false; }
    else if (!down && combo) {
        if (!combo_spoiled) g_kbd_switch = 1;      // the window manager does the switch
        combo = false;
    }
}

void kbd_irq(void) {
    u8 st = inb(0x64);
    if (st & 0x20) {            // byte is from the mouse
        mouse_irq();
        return;
    }
    u8 sc = inb(0x60);
    if (sc == 0xE0) { e0 = true; return; }
    bool rel = sc & 0x80;
    sc &= 0x7F;
    u8 mods = input_mods();

    if (e0) {
        e0 = false;
        u16 k = 0;
        switch (sc) {
        case 0x1D: g_keydown[KEY_CTRL] = !rel; return;
        case 0x38:                                  // right Alt: AltGr when the layout has one
            if (kbd_altgr_layout()) altgr = !rel;
            else { g_keydown[KEY_ALT] = !rel; combo_mod(!rel); }
            return;
        case 0x2A: case 0x36: return;
        case 0x37: k = KEY_PRTSC; break;
        case 0x48: k = KEY_UP; break;
        case 0x50: k = KEY_DOWN; break;
        case 0x4B: k = KEY_LEFT; break;
        case 0x4D: k = KEY_RIGHT; break;
        case 0x47: k = KEY_HOME; break;
        case 0x4F: k = KEY_END; break;
        case 0x49: k = KEY_PGUP; break;
        case 0x51: k = KEY_PGDN; break;
        case 0x52: k = KEY_INS; break;
        case 0x53: k = KEY_DEL; break;
        case 0x1C: k = KEY_ENTER; break;
        case 0x35: k = '/'; break;
        }
        if (!k) return;
        if (!rel) combo_spoiled = true;
        g_keydown[k] = !rel;
        push_key(k, mods, !rel);
        return;
    }

    switch (sc) {
    case 0x2A: case 0x36: g_keydown[KEY_SHIFT] = !rel; combo_mod(!rel); return;
    case 0x1D: g_keydown[KEY_CTRL] = !rel; return;
    case 0x38: g_keydown[KEY_ALT] = !rel; combo_mod(!rel); return;
    case 0x3A: if (!rel) caps = !caps; return;
    }
    if (!rel) combo_spoiled = true;

    u16 k = 0;
    if (sc >= 0x3B && sc <= 0x44) k = KEY_F1 + (sc - 0x3B);
    else if (sc == 0x57) k = KEY_F11;
    else if (sc == 0x58) k = KEY_F12;
    if (k) {
        g_keydown[k] = !rel;
        push_key(k, mods, !rel);
        return;
    }

    // KeyDown() and games see the key's position on a US keyboard, so WASD stays put
    int bk = base_key(sc);
    if (sc == 0x56) bk = '<';                       // the extra key left of Z (ISO boards)
    if (!bk) return;
    g_keydown[bk] = !rel;
    bool shift = mods & MOD_SHIFT;
    // keys outside the layout (Enter, Tab, Space, the keypad...) are the same everywhere
    bool in_layout = (sc >= 0x02 && sc <= 0x0D) || (sc >= 0x10 && sc <= 0x1B) || (sc >= 0x1E && sc <= 0x29) ||
                     (sc >= 0x2B && sc <= 0x35) || sc == 0x56;
    if (rel) {                                      // key up: the plain character, no dead keys
        u8 c = in_layout ? kbd_plain(sc) : 0;
        push_key(c ? c : (u8)lower_map[sc], mods, false);
        return;
    }
    if ((mods & (MOD_CTRL | MOD_ALT)) && !altgr) { // shortcuts: Ctrl+S is the key with S on it
        u8 c = in_layout ? kbd_plain(sc) : 0;
        push_key(c ? c : (u8)lower_map[sc], mods, true);
        return;
    }
    if (!in_layout) {
        u8 out[2];
        if (sc == 0x39 && kbd_dead_space(out)) { push_key(out[0], mods, true); return; }
        kbd_dead_clear();
        char c = shift ? upper_map[sc] : lower_map[sc];
        if (c) push_key((u8)c, mods, true);
        return;
    }
    u8 out[2];
    int n = kbd_translate(sc, shift, altgr, caps, out);
    for (int i = 0; i < n; i++) push_key(out[i], (u8)(mods & ~MOD_ALT), true);
}

// ------------------------------------------------------------------ mouse

static void ps2_wait_write(void) {
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) {}
}

static void ps2_wait_read(void) {
    for (int i = 0; i < 100000 && !(inb(0x64) & 1); i++) {}
}

static void mouse_write(u8 v) {
    ps2_wait_write();
    outb(0x64, 0xD4);
    ps2_wait_write();
    outb(0x60, v);
    ps2_wait_read();
    inb(0x60);                  // ACK
}

static u32 vm_cmd(u32 cmd, u32 arg, u32 *b, u32 *c, u32 *d) {
    u32 a, bb, cc, dd;
    __asm__ volatile("inl %%dx, %%eax"
                     : "=a"(a), "=b"(bb), "=c"(cc), "=d"(dd)
                     : "a"(0x564D5868), "b"(arg), "c"(cmd), "d"(0x5658));
    if (b) *b = bb;
    if (c) *c = cc;
    if (d) *d = dd;
    return a;
}

static bool vmmouse_init(void) {
    u32 b = 0;
    vm_cmd(10, 0, &b, NULL, NULL);                  // GETVERSION
    if (b != 0x564D5868) return false;
    vm_cmd(41, 0x45414552, NULL, NULL, NULL);       // enable
    u32 st = vm_cmd(40, 0, NULL, NULL, NULL);       // status
    if ((st & 0xFFFF) == 0) return false;
    u32 ver = vm_cmd(39, 1, NULL, NULL, NULL);      // read the version word
    if (ver != 0x3442554A) return false;
    vm_cmd(41, 0x53424152, NULL, NULL, NULL);       // request absolute mode
    return true;
}

// ---- VirtualBox's pointer: the "VMMDev" PCI device (80ee:cafe) tells where the host
// mouse is, so the pointer follows it without being captured. Requests are structs
// whose physical address is written to the device's port; the PS/2 mouse interrupt
// still fires on every movement, and then we ask for the position.
typedef struct { u32 size, version, type; i32 rc; u32 reserved1, reserved2; } VmmHeader;
static struct { VmmHeader h; u32 features; i32 x, y; } __attribute__((aligned(16))) vmm_mouse;
static struct { VmmHeader h; u32 version, ostype; } __attribute__((aligned(16))) vmm_info;
static u16 vmm_port;   // request sizes are exact: VirtualBox checks them (36 mouse, 32 guest info)
static bool vbox_abs;

static u32 pci_cfg_read(int bus, int dev, int fn, int off) {
    outl(0xCF8, 0x80000000u | (u32)bus << 16 | (u32)dev << 11 | (u32)fn << 8 | (off & 0xFC));
    return inl(0xCFC);
}

static void vmm_send(void *req, u32 size, u32 type) {
    VmmHeader *h = req;
    h->size = size;
    h->version = 0x10001;
    h->type = type;
    h->rc = -1;
    h->reserved1 = h->reserved2 = 0;
    outl(vmm_port, (u32)(u64)req);           // the kernel's memory is mapped 1:1
}

static bool vbox_mouse_init(void) {
    for (int dev = 0; dev < 32 && !vmm_port; dev++) {
        if (pci_cfg_read(0, dev, 0, 0) != 0xCAFE80EE) continue;
        u32 bar = pci_cfg_read(0, dev, 0, 0x10);
        if (bar & 1) vmm_port = (u16)(bar & ~3u);
    }
    if (!vmm_port) return false;
    vmm_info.version = 0x00010004;
    vmm_info.ostype = 0;
    vmm_send(&vmm_info, 32, 50);            // ReportGuestInfo
    vmm_mouse.features = 1;                              // the guest can take absolute positions
    vmm_mouse.x = vmm_mouse.y = 0;
    vmm_send(&vmm_mouse, 36, 2);           // SetMouseStatus
    if (vmm_mouse.h.rc < 0) { klog("mouse: VirtualBox pointer refused (%d)", vmm_mouse.h.rc); return false; }
    vmm_send(&vmm_mouse, 36, 1);           // GetMouseStatus
    return vmm_mouse.h.rc >= 0;
}

// true when the host gave a position (it does while mouse integration is on)
static bool vbox_position(int *x, int *y) {
    vmm_send(&vmm_mouse, 36, 1);
    if (vmm_mouse.h.rc < 0 || !(vmm_mouse.features & 2)) return false;    // 2: host wants absolute
    *x = (int)((i64)vmm_mouse.x * SCR_W / 65536);
    *y = (int)((i64)vmm_mouse.y * SCR_H / 65536);
    return true;
}

static u8 packet[3];
static int pkt_n;

static void mouse_update(int x, int y, int btn, int wheel) {
    x = CLAMP(x, 0, SCR_W - 1);
    y = CLAMP(y, 0, SCR_H - 1);
    u8 mods = input_mods();
    if (x != g_mouse_x || y != g_mouse_y) {
        g_mouse_x = x;
        g_mouse_y = y;
        Event e = { EV_MMOVE, mods, 0, (i16)x, (i16)y, 0 };
        input_push(&e);
    }
    int changed = btn ^ g_mouse_btn;
    for (int bit = 1; bit <= 4; bit <<= 1) {
        if (!(changed & bit)) continue;
        Event e = { (btn & bit) ? EV_MDOWN : EV_MUP, mods, (u16)bit, (i16)x, (i16)y, 0 };
        input_push(&e);
    }
    g_mouse_btn = btn;
    if (wheel) {
        Event e = { EV_WHEEL, mods, 0, (i16)x, (i16)y, (i16)wheel };
        input_push(&e);
    }
}

void mouse_irq(void) {
    u8 v = inb(0x60);
    if (g_mouse_absolute) {
        u32 st = vm_cmd(40, 0, NULL, NULL, NULL);
        if (st == 0xFFFF0000u) {     // error: re-enable
            vm_cmd(41, 0x45414552, NULL, NULL, NULL);
            vm_cmd(41, 0x53424152, NULL, NULL, NULL);
            return;
        }
        int count = st & 0xFFFF;
        while (count >= 4) {
            u32 x, y, z;
            u32 flags = vm_cmd(39, 4, &x, &y, &z);
            count -= 4;
            int btn = ((flags & 0x20) ? 1 : 0) | ((flags & 0x10) ? 2 : 0) | ((flags & 0x08) ? 4 : 0);
            int wheel = (i8)(u8)z;
            mouse_update((int)(x * SCR_W / 65536), (int)(y * SCR_H / 65536), btn, wheel);
        }
        return;
    }
    if (pkt_n == 0 && !(v & 0x08)) return;     // resync
    packet[pkt_n++] = v;
    if (pkt_n < 3) return;
    pkt_n = 0;
    if (packet[0] & 0xC0) return;              // overflow
    int dx = packet[1] - ((packet[0] & 0x10) ? 256 : 0);
    int dy = packet[2] - ((packet[0] & 0x20) ? 256 : 0);
    int btn = (packet[0] & 1) | ((packet[0] & 2) ? 2 : 0) | ((packet[0] & 4) ? 4 : 0);
    int ax, ay;
    if (vbox_abs && vbox_position(&ax, &ay)) {           // VirtualBox: where the host mouse is
        mouse_update(ax, ay, btn, 0);
        return;
    }
    int sp = g_settings.mouse_speed ? g_settings.mouse_speed : 2;
    mouse_update(g_mouse_x + dx * sp / 2, g_mouse_y - dy * sp / 2, btn, 0);
}

void input_init(void) {
    for (int i = 0; i < 32 && (inb(0x64) & 1); i++) inb(0x60);
    // enable the mouse port and its interrupt
    ps2_wait_write();
    outb(0x64, 0xA8);
    ps2_wait_write();
    outb(0x64, 0x20);
    ps2_wait_read();
    u8 cfg = inb(0x60);
    cfg |= 0x02;                 // IRQ12
    cfg &= ~0x20;                // mouse clock on
    ps2_wait_write();
    outb(0x64, 0x60);
    ps2_wait_write();
    outb(0x60, cfg);
    mouse_write(0xF6);           // defaults
    mouse_write(0xF4);           // streaming on
    g_mouse_absolute = vmmouse_init();
    if (!g_mouse_absolute) vbox_abs = vbox_mouse_init();
    klog("mouse: %s", g_mouse_absolute ? "absolute (vmmouse)" : vbox_abs ? "VirtualBox pointer (absolute, not captured)" : "PS/2 relative");
    for (int i = 0; i < 32 && (inb(0x64) & 1); i++) inb(0x60);
}
