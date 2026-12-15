// ac97.c - Intel AC'97 sound card (VirtualBox "AC97", QEMU -device AC97).
// The PC speaker only beeps inside the machine; VirtualBox on Windows never sends it
// to the host. So every tone the speaker plays is also synthesized here and streamed
// through the AC'97 PCM-out DMA engine at 48 kHz, 16-bit stereo.
//
// DMA: a ring of 32 buffer descriptors. The timer tick keeps AHEAD buffers queued in
// front of the one being played, so a new note starts within ~40 ms.
#include "kernel.h"

#define NBUF 32
#define FRAMES 512               // stereo frames per buffer: 10.7 ms at 48 kHz
#define AHEAD 4
#define RATE 48000
#define AMP 2600                 // about -22 dBFS: comfortable on headphones at full volume

typedef struct { u32 addr; u16 samples; u16 flags; } __attribute__((packed)) Bdl;

static u16 nam, nabm;            // mixer and bus-master I/O bases
static Bdl *bdl;
static i16 *bufs;
static int next_fill;
static volatile u32 cur_hz;
static u32 phase, env;           // env: 0..256 fade in / out, no clicks
bool g_ac97;

static u32 pci_rd(int bus, int dev, int fn, int off) {
    outl(0xCF8, 0x80000000u | (bus << 16) | (dev << 11) | (fn << 8) | (off & 0xFC));
    return inl(0xCFC);
}
static void pci_wr(int bus, int dev, int fn, int off, u32 v) {
    outl(0xCF8, 0x80000000u | (bus << 16) | (dev << 11) | (fn << 8) | (off & 0xFC));
    outl(0xCFC, v);
}

static void wait_ms(u64 ms) {
    u64 end = g_ticks + ms;
    while (g_ticks < end) cpu_hlt();
}

// a square wave, softened: the edges are not instant, and notes fade in and out
static void fill(int i) {
    i16 *p = bufs + i * FRAMES * 2;
    u32 hz = cur_hz;
    u32 step = hz ? (u32)(((u64)hz << 32) / RATE) : 0;
    for (int k = 0; k < FRAMES; k++) {
        if (hz && env < 256) env += 2;
        else if (!hz && env > 0) env -= 2;
        i32 s = 0;
        if (env) {
            phase += step;
            // trapezoid: square with short slopes (less harsh than a pure square)
            u32 ph = phase >> 24;                       // 0..255
            i32 v;
            if (ph < 8) v = -256 + ph * 64;
            else if (ph < 120) v = 256;
            else if (ph < 136) v = 256 - (ph - 120) * 32;
            else if (ph < 248) v = -256;
            else v = -256 + (ph - 248) * 32;
            if (v > 256) v = 256;
            s = v * AMP / 256 * (i32)env / 256;
        } else phase = 0;
        p[k * 2] = (i16)s;
        p[k * 2 + 1] = (i16)s;
    }
}

void ac97_tone(u32 hz) { cur_hz = hz > 20000 ? 0 : hz; }

// called from the timer tick: keep the ring topped up, restart after an underrun
void ac97_pump(void) {
    if (!g_ac97) return;
    int civ = inb(nabm + 0x14) & 31;
    while (next_fill != (civ + AHEAD) % NBUF) {
        fill(next_fill);
        next_fill = (next_fill + 1) % NBUF;
    }
    outb(nabm + 0x15, (next_fill + NBUF - 1) % NBUF);            // last valid index
    u16 sr = inw(nabm + 0x16);
    if (sr & 0x1C) outw(nabm + 0x16, 0x1C);                     // clear status bits
    if (sr & 1) outb(nabm + 0x1B, 0x01);                        // halted: run again
}

void ac97_init(void) {
    int bus = -1, dev = 0;
    static const u16 ids[] = { 0x2415, 0x2425, 0x2445, 0x2485, 0x24C5, 0x24D5, 0x266E, 0x27DE };
    for (int b = 0; b < 4 && bus < 0; b++)
        for (int d = 0; d < 32; d++) {
            u32 id = pci_rd(b, d, 0, 0);
            if ((id & 0xFFFF) != 0x8086) continue;
            for (int k = 0; k < COUNT(ids); k++) if ((id >> 16) == ids[k]) { bus = b; dev = d; }
            if (bus >= 0) break;
        }
    if (bus < 0) { klog("sound: no AC97 card, PC speaker only"); return; }
    nam = pci_rd(bus, dev, 0, 0x10) & 0xFFFC;
    nabm = pci_rd(bus, dev, 0, 0x14) & 0xFFFC;
    pci_wr(bus, dev, 0, 0x04, pci_rd(bus, dev, 0, 0x04) | 0x05);     // I/O space + bus master
    outl(nabm + 0x2C, 0x00000002);                                   // out of cold reset
    wait_ms(20);
    outw(nam + 0x00, 0x0000);                                        // codec reset
    wait_ms(20);
    outw(nam + 0x02, 0x0000);                                        // master: 0 dB, unmuted
    outw(nam + 0x04, 0x0000);                                        // headphone out
    outw(nam + 0x18, 0x0808);                                        // PCM out: 0 dB
    if (inw(nam + 0x28) & 1) {                                       // variable rate: ask for 48 kHz
        outw(nam + 0x2A, inw(nam + 0x2A) | 1);
        outw(nam + 0x2C, RATE);
    }
    // the DMA ring
    bdl = kcalloc_sys(sizeof(Bdl) * NBUF + 64);
    bdl = (Bdl *)(((u64)bdl + 7) & ~7ull);
    bufs = kcalloc_sys(NBUF * FRAMES * 4 + 64);
    bufs = (i16 *)(((u64)bufs + 15) & ~15ull);
    for (int i = 0; i < NBUF; i++) {
        bdl[i].addr = (u32)(u64)(bufs + i * FRAMES * 2);
        bdl[i].samples = FRAMES * 2;
        bdl[i].flags = 0;
    }
    outb(nabm + 0x1B, 0x02);                                         // reset the PCM-out channel
    wait_ms(2);
    outb(nabm + 0x1B, 0x00);
    outl(nabm + 0x10, (u32)(u64)bdl);
    next_fill = 0;
    for (int i = 0; i < AHEAD; i++) fill(next_fill++);
    outb(nabm + 0x15, AHEAD - 1);
    outb(nabm + 0x1B, 0x01);                                         // run
    g_ac97 = true;
    klog("sound: AC97 at %02x:%02x, mixer %x, bus master %x, %d Hz", bus, dev, nam, nabm, RATE);
}
