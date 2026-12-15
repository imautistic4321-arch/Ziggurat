// ata.c - ATA PIO driver for the primary master disk (LBA28, polling).
#include "kernel.h"

#define IO   0x1F0
#define CTRL 0x3F6

#define ST_ERR 0x01
#define ST_DRQ 0x08
#define ST_DF  0x20
#define ST_BSY 0x80

static bool present;
static u32 total_sectors;

static void delay400(void) {
    for (int i = 0; i < 4; i++) inb(CTRL);
}

// Waits are measured in time, not in loop rounds: under VirtualBox every port read
// is slow, and millions of them made a disk that never answers look like a hang.
#define WAIT_MS 1500

static u8 status(void) {
    u8 v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"((u16)(IO + 7)));   // not logged: polled a lot
    return v;
}

static bool wait_not_busy(void) {
    u64 end = g_ticks + WAIT_MS;
    for (u32 i = 0;; i++) {
        u8 s = status();
        if (s == 0xFF) return false;                   // nothing there
        if (!(s & ST_BSY)) return true;
        if ((i & 255) == 255 && g_ticks > end) return false;
    }
}

static bool wait_drq(void) {
    u64 end = g_ticks + WAIT_MS;
    for (u32 i = 0;; i++) {
        u8 s = status();
        if (s == 0xFF) return false;
        if (!(s & ST_BSY)) {
            if (s & (ST_ERR | ST_DF)) return false;
            if (s & ST_DRQ) return true;
        }
        if ((i & 255) == 255 && g_ticks > end) return false;
    }
}

// a disk that stops answering is dropped, so the system carries on without it
static void give_up(const char *what, u32 lba) {
    klog("ata: the disk did not answer (%s, sector %u, status %02x); going on without it", what, lba, status());
    present = false;
}

bool ata_init(void) {
    outb(CTRL, 0x02);           // no interrupts
    outb(IO + 6, 0xA0);
    delay400();
    u8 s = inb(IO + 7);
    if (s == 0x00 || s == 0xFF) return false;
    if (!wait_not_busy()) { klog("ata: disk stays busy, ignoring it"); return false; }
    outb(IO + 2, 0);
    outb(IO + 3, 0);
    outb(IO + 4, 0);
    outb(IO + 5, 0);
    outb(IO + 7, 0xEC);         // IDENTIFY
    delay400();
    if (inb(IO + 7) == 0) return false;
    if (!wait_not_busy()) return false;
    if (inb(IO + 4) || inb(IO + 5)) return false;   // not ATA (ATAPI etc.)
    if (!wait_drq()) return false;
    u16 id[256];
    for (int i = 0; i < 256; i++) id[i] = inw(IO);
    total_sectors = id[60] | ((u32)id[61] << 16);
    present = total_sectors > 0 && (id[49] & (1 << 9));      // needs LBA addressing
    if (!present) klog("ata: disk without LBA support, ignoring it");
    klog("ata: disk with %u sectors (%u MB)", total_sectors, total_sectors / 2048);
    return present;
}




static bool rw(u32 lba, u32 count, void *buf, bool write) {
    u16 *p = buf;
    while (count) {
        u32 n = count > 255 ? 255 : count;
        if (!wait_not_busy()) { give_up("busy", lba); return false; }
        outb(IO + 6, 0xE0 | ((lba >> 24) & 0x0F));
        delay400();                                   // let the drive see it was selected
        if (!wait_not_busy()) { give_up("select", lba); return false; }
        outb(IO + 2, (u8)n);
        outb(IO + 3, lba & 0xFF);
        outb(IO + 4, (lba >> 8) & 0xFF);
        outb(IO + 5, (lba >> 16) & 0xFF);
        outb(IO + 7, write ? 0x30 : 0x20);
        for (u32 s = 0; s < n; s++) {
            delay400();
            if (!wait_drq()) {
                if (status() & (ST_ERR | ST_DF)) { klog("ata: error reading sector %u", lba + s); return false; }
                give_up(write ? "write" : "read", lba + s);
                return false;
            }
            // one string instruction per sector: VirtualBox moves the whole sector at once,
            // where 256 single port reads took a trip to the host each (64 s for 6 MB)
            u64 words = 256;
            if (write) __asm__ volatile("rep outsw" : "+S"(p), "+c"(words) : "d"((u16)IO) : "memory");
            else __asm__ volatile("rep insw" : "+D"(p), "+c"(words) : "d"((u16)IO) : "memory");
        }
        if (write) {
            outb(IO + 7, 0xE7);     // flush cache
            if (!wait_not_busy()) { give_up("flush", lba); return false; }
        }
        lba += n;
        count -= n;
    }
    return true;
}

bool ata_read(u32 lba, u32 count, void *buf) {
    g_disk_reads += count; g_disk_last_lba = lba;
    return present && rw(lba, count, buf, false);
}

bool ata_write(u32 lba, u32 count, const void *buf) {
    g_disk_writes += count; g_disk_last_lba = lba;
    return present && rw(lba, count, (void *)buf, true);
}

// Identifies whatever sits at one of the four legacy IDE positions, for the
// power-on screen. Returns 0 nothing, 1 hard disk, 2 CD/DVD (ATAPI).
int ata_probe(int channel, int slave, char *model, int cap, u32 *sectors) {
    u16 io = channel ? 0x170 : 0x1F0, ctl = channel ? 0x376 : 0x3F6;
    model[0] = 0;
    if (sectors) *sectors = 0;
    outb(ctl, 0x02);
    outb(io + 6, slave ? 0xB0 : 0xA0);
    for (int i = 0; i < 4; i++) inb(ctl);
    u8 s = inb(io + 7);
    if (s == 0x00 || s == 0xFF) return 0;
    outb(io + 2, 0);
    outb(io + 3, 0);
    outb(io + 4, 0);
    outb(io + 5, 0);
    outb(io + 7, 0xEC);
    for (int i = 0; i < 4; i++) inb(ctl);
    if (inb(io + 7) == 0) return 0;
    int type = 1;
    u32 i;
    for (i = 0; i < 2000000 && (inb(io + 7) & 0x80); i++) {}
    if (i == 2000000) return 0;
    if (inb(io + 4) == 0x14 && inb(io + 5) == 0xEB) {
        type = 2;
        outb(io + 7, 0xA1);     // IDENTIFY PACKET DEVICE
        for (int k = 0; k < 4; k++) inb(ctl);
    }
    for (i = 0; i < 2000000; i++) {
        u8 st = inb(io + 7);
        if (st & 0x80) continue;
        if (st & 0x01) return type == 2 ? 2 : 0;
        if (st & 0x08) break;
    }
    if (i == 2000000) return type == 2 ? 2 : 0;
    u16 id[256];
    for (int k = 0; k < 256; k++) id[k] = inw(io);
    int n = 0;
    for (int k = 27; k <= 46 && n + 2 < cap; k++) {
        model[n++] = (char)(id[k] >> 8);
        model[n++] = (char)(id[k] & 0xFF);
    }
    model[n] = 0;
    while (n && model[n - 1] == ' ') model[--n] = 0;
    if (sectors && type == 1) *sectors = id[60] | ((u32)id[61] << 16);
    // leave the primary master selected for the disk driver
    outb(0x1F6, 0xA0);
    return type;
}

// true when the first sector and the file system region are empty
bool ata_blank(void) {
    static u8 buf[512];
    if (!ata_read(0, 1, buf)) return false;
    for (int i = 0; i < 512; i++) if (buf[i]) return false;
    if (!ata_read(4096, 1, buf)) return false;
    for (int i = 0; i < 512; i++) if (buf[i]) return false;
    return true;
}
