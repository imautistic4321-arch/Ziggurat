// activity.c - what the machine is doing, shown when no tab is open.
// Every port access goes through io_note() (see the inb/outb helpers in kernel.h),
// every interrupt is counted in arch.c, disk sectors in ata.c and task CPU time on the
// timer tick. This file keeps those numbers and draws them as a live screen.
#include "kernel.h"

IoEvent g_io_ring[IO_RING];
u32 g_io_head;
u32 g_io_count[4096];
u64 g_io_total;
u64 g_irq_count[16];
u64 g_exc_count;
u64 g_disk_reads, g_disk_writes;
u32 g_disk_last_lba;
char g_klog[KLOG_LINES][80];
int g_klog_head;

void io_note(u16 port, u32 val, int out, int size) {
    g_io_total++;
    if (port < 4096) g_io_count[port]++;
    // repeats fold into one line with a count: the same access among the last few
    // (the timer's EOI and the serial poll alternate a thousand times a second)
    for (u32 k = 1; k <= 4 && k <= g_io_head; k++) {
        IoEvent *e = &g_io_ring[(g_io_head - k) % IO_RING];
        if (e->port == port && e->out == out && e->size == size) {
            e->count++;
            e->val = val;
            e->tick = g_ticks;
            return;
        }
    }
    IoEvent *e = &g_io_ring[g_io_head % IO_RING];
    e->tick = g_ticks; e->port = port; e->out = (u8)out; e->size = (u8)size; e->val = val; e->count = 1;
    g_io_head++;
}

void klog_keep(const char *line) {
    char *d = g_klog[g_klog_head++ % KLOG_LINES];
    snprintf(d, 80, "%5llu.%03llu %s", g_ticks / 1000, g_ticks % 1000, line);
    for (char *p = d; *p; p++) if (*p == '\n') *p = 0;
}

static const char *port_name(u16 p) {
    switch (p) {
    case 0x20: case 0x21: return "PIC master";
    case 0xA0: case 0xA1: return "PIC slave";
    case 0x40: return "PIT ch0 timer";
    case 0x42: return "PIT ch2 speaker";
    case 0x43: return "PIT mode";
    case 0x60: return "PS/2 data";
    case 0x64: return "PS/2 status/cmd";
    case 0x61: return "speaker gate";
    case 0x70: return "CMOS index";
    case 0x71: return "CMOS data (RTC)";
    case 0x80: return "POST/delay";
    case 0xCF8: return "PCI config addr";
    case 0xCFC: return "PCI config data";
    case 0x1F0: return "ATA data";
    case 0x1F1: return "ATA features";
    case 0x1F2: return "ATA sector count";
    case 0x1F3: case 0x1F4: case 0x1F5: return "ATA LBA";
    case 0x1F6: return "ATA drive/head";
    case 0x1F7: return "ATA cmd/status";
    case 0x3F6: return "ATA control";
    case 0x170: case 0x177: case 0x376: return "ATA secondary";
    case 0x3F8: return "COM1 data";
    case 0x3F9: return "COM1 int enable";
    case 0x3FA: return "COM1 FIFO";
    case 0x3FB: return "COM1 line ctrl";
    case 0x3FC: return "COM1 modem ctrl";
    case 0x3FD: return "COM1 line status";
    case 0x5658: return "VMware backdoor";
    }
    if (p >= 0x3C0 && p < 0x3E0) return "VGA";
    return "";
}

// ------------------------------------------------------------------ machine facts, read once
static char cpu_name[64], cpu_vendor[16], cpu_feat[96];
static int cpu_family, cpu_model, hypervisor;
static u64 tsc_hz;
typedef struct { u8 bus, dev, fn; u16 vendor, device; u8 cls, sub; } Pci;
static Pci pci[48];
static int npci;

static void cpuid2(u32 leaf, u32 sub, u32 *a, u32 *b, u32 *c, u32 *d) {
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(sub));
}
static u32 pci_cfg(int bus, int dev, int fn, int off) {
    outl(0xCF8, 0x80000000u | (bus << 16) | (dev << 11) | (fn << 8) | (off & 0xFC));
    return inl(0xCFC);
}
static const char *pci_class(u8 cls, u8 sub) {
    switch (cls) {
    case 0x01: return sub == 1 ? "IDE controller" : sub == 6 ? "SATA controller" : "storage";
    case 0x02: return "network";
    case 0x03: return "display";
    case 0x04: return sub == 3 ? "HD audio" : "audio";
    case 0x06: return sub == 0 ? "host bridge" : sub == 1 ? "ISA bridge" : sub == 4 ? "PCI bridge" : "bridge";
    case 0x08: return "system";
    case 0x0C: return sub == 3 ? "USB" : sub == 5 ? "SMBus" : "serial bus";
    }
    return "device";
}

void activity_init(void) {
    u32 a, b, c, d;
    cpu_brand(cpu_name, sizeof cpu_name);
    cpuid2(0, 0, &a, &b, &c, &d);
    memcpy(cpu_vendor, &b, 4); memcpy(cpu_vendor + 4, &d, 4); memcpy(cpu_vendor + 8, &c, 4); cpu_vendor[12] = 0;
    u32 maxleaf = a, ebx7 = 0;
    cpuid2(1, 0, &a, &b, &c, &d);
    cpu_family = ((a >> 8) & 15) + ((a >> 20) & 0xFF);
    cpu_model = ((a >> 4) & 15) | (((a >> 16) & 15) << 4);
    hypervisor = (c >> 31) & 1;
    if (maxleaf >= 7) { u32 x, y, z; cpuid2(7, 0, &x, &ebx7, &y, &z); }
    struct { u32 reg; int bit; const char *n; } fl[] = {
        { d, 25, "sse" }, { d, 26, "sse2" }, { c, 0, "sse3" }, { c, 9, "ssse3" }, { c, 19, "sse4.1" },
        { c, 20, "sse4.2" }, { c, 28, "avx" }, { ebx7, 5, "avx2" }, { c, 25, "aes" }, { c, 30, "rdrand" },
        { c, 23, "popcnt" } };
    cpu_feat[0] = 0;
    for (int i = 0; i < COUNT(fl); i++)
        if ((fl[i].reg >> fl[i].bit) & 1) { strlcat(cpu_feat, fl[i].n, sizeof cpu_feat); strlcat(cpu_feat, " ", sizeof cpu_feat); }
    for (int bus = 0; bus < 4; bus++)
        for (int dev = 0; dev < 32; dev++)
            for (int fn = 0; fn < 8; fn++) {
                u32 id = pci_cfg(bus, dev, fn, 0);
                if ((id & 0xFFFF) == 0xFFFF) { if (!fn) break; continue; }
                if (npci < COUNT(pci)) {
                    u32 cl = pci_cfg(bus, dev, fn, 8);
                    Pci *p = &pci[npci++];
                    p->bus = bus; p->dev = dev; p->fn = fn; p->vendor = id & 0xFFFF; p->device = id >> 16;
                    p->cls = cl >> 24; p->sub = (cl >> 16) & 0xFF;
                }
                if (!fn && !(pci_cfg(bus, dev, 0, 12) & 0x800000)) break;
            }
}

// ------------------------------------------------------------------ rates, once a second
static int load_hist[120], load_n;
static u64 r_t, r_tsc, r_idle, r_irq[16], s_irq[16], r_io, s_io, r_sw, s_sw, r_dr, r_dw, s_dr, s_dw;
static u64 task_ms_last[MAX_TASKS];
static int task_pct[MAX_TASKS];
extern u64 g_switches;

static void rates(void) {
    if (r_t && g_ticks - r_t < 1000) return;
    u64 now = rdtsc(), idle = g_idle_tsc;
    if (r_t) {
        u64 dt = g_ticks - r_t, dtsc = now - r_tsc;
        tsc_hz = dtsc * 1000 / (dt ? dt : 1);
        int load = dtsc ? 100 - (int)((idle - r_idle) * 100 / dtsc) : 0;
        load = CLAMP(load, 0, 100);
        memmove(load_hist, load_hist + 1, sizeof load_hist - sizeof(int));
        load_hist[119] = load;
        if (load_n < 120) load_n++;
        for (int i = 0; i < 16; i++) r_irq[i] = (g_irq_count[i] - s_irq[i]) * 1000 / dt;
        r_io = (g_io_total - s_io) * 1000 / dt;
        r_sw = (g_switches - s_sw) * 1000 / dt;
        r_dr = (g_disk_reads - s_dr) * 1000 / dt;
        r_dw = (g_disk_writes - s_dw) * 1000 / dt;
        for (int i = 0; i < MAX_TASKS; i++) {
            Task *t = task_at(i);
            if (!t) { task_ms_last[i] = 0; continue; }
            task_pct[i] = (int)((t->cpu_ms - task_ms_last[i]) * 100 / dt);
            task_ms_last[i] = t->cpu_ms;
        }
    }
    for (int i = 0; i < 16; i++) s_irq[i] = g_irq_count[i];
    s_io = g_io_total; s_sw = g_switches; s_dr = g_disk_reads; s_dw = g_disk_writes;
    r_t = g_ticks; r_tsc = now; r_idle = idle;
}

// ------------------------------------------------------------------ drawing
#define BG C_BLUE
#define TX C_WHITE
#define HI C_YELLOW
#define DIM C_LTCYAN
static Canvas *cv;
static int top;
static void tx(int col, int row, int fg, const char *fmt, ...) {
    char b[160];
    va_list ap; va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    g_textn(cv, col * 8, top + row * 8, b, 80 - col, fg, -1);
}
static void head(int col, int row, const char *s) {
    tx(col, row, HI, "%s", s);
    int w = (int)strlen(s) * 8;
    g_hline(cv, col * 8 + w + 4, col * 8 + 39 * 8 - 4, top + row * 8 + 4, C_LTBLUE);
}

static const char *irq_names[16] = { "PIT timer", "keyboard", "cascade", "COM2", "COM1 serial", "LPT2", "floppy",
    "LPT1", "RTC", "free", "free", "e1000 net", "PS/2 mouse", "FPU", "ATA primary", "ATA second" };

void activity_draw(Canvas *c, int y0, int h) {
    rates();
    cv = c; top = y0;
    g_rect(c, 0, y0, SCR_W, h, BG);
    int rows = h / 8;
    tx(0, 0, HI, "LIVE MACHINE VIEW");
    tx(18, 0, DIM, "what this PC is doing right now  -  [LEARN] [TERM] [GAMES] above");

    // ---- left column
    int r = 2;
    head(0, r++, "CPU");
    tx(1, r++, TX, "%.38s", cpu_name);
    tx(1, r++, TX, "%s  family %d model %d", cpu_vendor, cpu_family, cpu_model);
    tx(1, r++, TX, "TSC %llu MHz  %s", tsc_hz / 1000000, hypervisor ? "inside a hypervisor" : "bare metal");
    tx(1, r++, DIM, "%.38s", cpu_feat);
    int load = load_n ? load_hist[119] : 0;
    tx(1, r++, TX, "load %3d%%   context switches %llu/s", load, r_sw);
    int gx = 8, gy = top + r * 8 + 1, gw = 240, gh = 28;
    g_box(c, gx - 1, gy - 1, gw + 2, gh + 2, C_LTBLUE);
    for (int i = 0; i < 120; i++) {
        int v = load_hist[i] * gh / 100;
        if (v) g_rect(c, gx + i * 2, gy + gh - v, 2, v, load_hist[i] > 80 ? C_LTRED : load_hist[i] > 40 ? C_YELLOW : C_LTGREEN);
    }
    g_text(c, gx + gw + 8, gy + 4, "load,", DIM, -1);
    g_text(c, gx + gw + 8, gy + 14, "2 min", DIM, -1);
    r += 4;
    u64 up = g_ticks / 1000;
    tx(1, r++, TX, "up %lluh %02llum %02llus   timer tick %llu", up / 3600, up / 60 % 60, up % 60, g_ticks);
    tx(1, r++, DIM, "rdtsc %016llx", rdtsc());
    r++;
    head(0, r++, "MEMORY");
    u64 total, used, blocks;
    heap_stats(&total, &used, &blocks);
    tx(1, r++, TX, "RAM %llu MB   heap %llu of %llu KB", g_ram_bytes >> 20, used >> 10, total >> 10);
    g_rect(c, 8, top + r * 8 + 2, 37 * 8, 4, C_LTBLUE);
    g_rect(c, 8, top + r * 8 + 2, MAX(1, (int)(used * 37 * 8 / (total ? total : 1))), 4, HI);
    r++;
    tx(1, r++, DIM, "%llu blocks allocated", blocks);
    r++;
    head(0, r++, "TASKS");
    tx(1, r++, DIM, " id name                 state   cpu");
    for (int i = 0; i < MAX_TASKS && r < 38; i++) {
        Task *t = task_at(i);
        if (!t) continue;
        tx(1, r++, t == g_cur ? HI : TX, "%3d %-20.20s %-6s %3d%%", t->id, t->name,
           t->state == TS_SLEEP ? "sleep" : "ready", task_pct[i]);
    }
    r++;
    head(0, r++, "DISK");
    tx(1, r++, TX, "sectors read %llu  written %llu", g_disk_reads, g_disk_writes);
    tx(1, r++, TX, "now %llu/s in, %llu/s out, last LBA %u", r_dr, r_dw, g_disk_last_lba);
    r++;
    head(0, r++, "KERNEL LOG");
    for (int i = 6; i >= 1 && r < rows; i--) {
        int k = g_klog_head - i;
        if (k < 0) continue;
        tx(1, r++, DIM, "%.38s", g_klog[k % KLOG_LINES]);
    }

    // ---- right column
    int cx = 41;
    r = 2;
    head(cx, r++, "INTERRUPTS   total     per second");
    for (int i = 0; i < 16; i++) {
        if (!g_irq_count[i] && i != 0 && i != 1 && i != 12) continue;
        tx(cx + 1, r, TX, "IRQ%-2d %-11s %9llu %6llu", i, irq_names[i], g_irq_count[i], r_irq[i]);
        int bar = r_irq[i] >= 1000 ? 40 : (int)(r_irq[i] * 40 / 1000);
        if (r_irq[i] && bar < 1) bar = 1;
        if (bar) g_hline(c, (cx + 1) * 8, (cx + 1) * 8 + bar, top + r * 8 + 7, HI);
        r++;
    }
    tx(cx + 1, r++, g_exc_count ? C_LTRED : DIM, "CPU exceptions caught: %llu", g_exc_count);
    r++;
    head(cx, r++, "PORT I/O: CPU <-> hardware");
    tx(cx + 1, r++, DIM, "%llu accesses/s, %llu total", r_io, g_io_total);
    for (u32 k = 0; k < IO_RING && r < 36; k++) {
        if (g_io_head < k + 1) break;
        IoEvent *e = &g_io_ring[(g_io_head - 1 - k) % IO_RING];
        char cnt[16] = "";
        if (e->count > 1) snprintf(cnt, sizeof cnt, " x%u", e->count);
        u64 age = g_ticks - e->tick;
        tx(cx + 1, r++, age < 300 ? HI : age < 3000 ? TX : DIM, "%s %03X %s %0*X %-15.15s%s",
           e->out ? "OUT" : "IN ", e->port, e->out ? "<-" : "->", e->size * 2, e->val, port_name(e->port), cnt);
    }
    r = 37;
    head(cx, r++, "BUSIEST PORTS");
    int best[6] = { -1, -1, -1, -1, -1, -1 };
    for (int p = 0; p < 4096; p++) {
        if (!g_io_count[p]) continue;
        for (int s = 0; s < 6; s++)
            if (best[s] < 0 || g_io_count[p] > g_io_count[best[s]]) {
                for (int m = 5; m > s; m--) best[m] = best[m - 1];
                best[s] = p;
                break;
            }
    }
    for (int s = 0; s < 6 && best[s] >= 0; s += 2) {
        char a[24], b[24] = "";
        snprintf(a, sizeof a, "%03X %-7.7s%7u", best[s], port_name(best[s]), g_io_count[best[s]]);
        if (best[s + 1] >= 0) snprintf(b, sizeof b, "%03X %-7.7s%7u", best[s + 1], port_name(best[s + 1]), g_io_count[best[s + 1]]);
        tx(cx + 1, r++, TX, "%-18s %s", a, b);
    }
    r++;
    head(cx, r++, "PCI BUS");
    for (int i = 0; i < npci && r < rows; i++)
        tx(cx + 1, r++, TX, "%02x:%02x.%d %04x:%04x %s", pci[i].bus, pci[i].dev, pci[i].fn, pci[i].vendor,
           pci[i].device, pci_class(pci[i].cls, pci[i].sub));
}
