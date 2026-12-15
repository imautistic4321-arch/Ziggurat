// arch.c - GDT/TSS, interrupts, timer, CPU faults, paging, clock, power.
#include "kernel.h"

typedef struct __attribute__((packed)) {
    u16 off0, sel;
    u8  ist, attr;
    u16 off1;
    u32 off2, zero;
} IdtEntry;

typedef struct __attribute__((packed)) {
    u16 limit;
    u64 base;
} DescPtr;

typedef struct __attribute__((packed)) {
    u32 r0;
    u64 rsp0, rsp1, rsp2;
    u64 r1;
    u64 ist[7];
    u64 r2;
    u16 r3, iomap;
} Tss;

static IdtEntry idt[256];
static u64 gdt[5];
static Tss tss;
static u8 ist_stack[16384] __attribute__((aligned(16)));
extern u64 isr_table[48];
volatile u64 g_ticks;
u64 g_ram_bytes;

static const char *exc_names[32] = {
    "divide by zero", "debug", "NMI", "breakpoint", "overflow", "bound range",
    "invalid opcode", "device not available", "double fault", "coprocessor overrun",
    "invalid TSS", "segment not present", "stack fault", "general protection fault",
    "page fault", "reserved", "x87 error", "alignment check", "machine check",
    "SIMD float error", "virtualization", "control protection", "reserved", "reserved",
    "reserved", "reserved", "reserved", "reserved", "hypervisor injection",
    "VMM communication", "security", "reserved",
};

static void set_gate(int v, u64 handler, int ist) {
    idt[v].off0 = handler & 0xFFFF;
    idt[v].sel = 0x08;
    idt[v].ist = ist;
    idt[v].attr = 0x8E;
    idt[v].off1 = (handler >> 16) & 0xFFFF;
    idt[v].off2 = handler >> 32;
    idt[v].zero = 0;
}

static void gdt_init(void) {
    gdt[0] = 0;
    gdt[1] = 0x00AF9A000000FFFFull;     // code64
    gdt[2] = 0x00CF92000000FFFFull;     // data
    u64 base = (u64)&tss, limit = sizeof(tss) - 1;
    gdt[3] = (limit & 0xFFFF) | ((base & 0xFFFFFF) << 16) | (0x89ull << 40) |
             (((limit >> 16) & 0xF) << 48) | (((base >> 24) & 0xFF) << 56);
    gdt[4] = base >> 32;
    tss.ist[0] = ((u64)ist_stack + sizeof(ist_stack)) & ~15ull;
    tss.iomap = sizeof(tss);
    DescPtr p = { sizeof(gdt) - 1, (u64)gdt };
    __asm__ volatile(
        "lgdt %0\n"
        "pushq $0x08\n"
        "leaq 1f(%%rip), %%rax\n"
        "pushq %%rax\n"
        "lretq\n"
        "1:\n"
        "movw $0x10, %%ax\n"
        "movw %%ax, %%ds\n"
        "movw %%ax, %%es\n"
        "movw %%ax, %%ss\n"
        "movw $0x18, %%ax\n"
        "ltr %%ax\n"
        :: "m"(p) : "rax", "memory");
}

static void pic_remap(void) {
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait();
    outb(0xA1, 0x28); io_wait();
    outb(0x21, 0x04); io_wait();
    outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait();
    outb(0xA1, 0x01); io_wait();
    outb(0x21, 0xF8);              // timer, keyboard, cascade
    outb(0xA1, 0xEF);              // IRQ12 (mouse)
}

static void pit_init(void) {
    u16 div = 1193;                // ~1000 Hz
    outb(0x43, 0x36);
    outb(0x40, div & 0xFF);
    outb(0x40, div >> 8);
}

void arch_init(void) {
    gdt_init();
    for (int i = 0; i < 48; i++) {
        int ist = (i == 8 || i == 12 || i == 13 || i == 14) ? 1 : 0;
        set_gate(i, isr_table[i], ist);
    }
    DescPtr p = { sizeof(idt) - 1, (u64)idt };
    __asm__ volatile("lidt %0" :: "m"(p));
    pic_remap();
    pit_init();
}

// The boot loader maps 0..4 GiB with 2 MiB pages. Split the first 2 MiB into
// 4 KiB pages and leave page 0 unmapped, so null pointers fault.
static u64 low_pt[512] __attribute__((aligned(4096)));

void paging_init(void) {
    for (int i = 0; i < 512; i++) low_pt[i] = ((u64)i * 4096) | 3;
    low_pt[0] = 0;
    u64 *pd0 = (u64 *)0x3000;
    pd0[0] = (u64)low_pt | 3;
    __asm__ volatile("mov %%cr3, %%rax; mov %%rax, %%cr3" ::: "rax", "memory");
}

static void exception(IntFrame *f) {
    u64 cr2;
    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    Task *t = g_cur;
    const char *name = exc_names[f->vector & 31];
    if (t && !t->system && t->stack) {
        // blame the task, not the system: send it to fault_resume_stub
        if (f->vector == 14)
            snprintf(t->fault, sizeof t->fault, "%s: bad memory access at %p (code at %p)",
                     name, (void *)cr2, (void *)f->rip);
        else
            snprintf(t->fault, sizeof t->fault, "%s (code at %p)", name, (void *)f->rip);
        klog("task %d '%s' fault: %s", t->id, t->name, t->fault);
        f->rip = (u64)fault_resume_stub;
        f->rsp = ((u64)t->stack + 65536) & ~15ull;
        f->cs = 0x08;
        f->ss = 0x10;
        f->rflags = 0x202;
        return;
    }
    panic("CPU exception %llu (%s) in %s\n"
          "error=%llx rip=%llx rsp=%llx cr2=%llx\n"
          "rax=%llx rbx=%llx rcx=%llx rdx=%llx",
          f->vector, name, t ? t->name : "boot", f->error, f->rip, f->rsp, cr2,
          f->rax, f->rbx, f->rcx, f->rdx);
}

void isr_dispatch(IntFrame *f) {
    if (f->vector < 32) {
        g_exc_count++;
        exception(f);
        return;
    }
    int irq = (int)f->vector - 32;
    if (irq >= 0 && irq < 16) g_irq_count[irq]++;
    if (irq == 0) {
        g_ticks++;
        if (g_cur) g_cur->cpu_ms++;
        if ((g_ticks & 7) == 0) g_resched = 1;
        sound_tick();
        serial_poll();
    } else if (irq == 1) {
        kbd_irq();
    } else if (irq == 12) {
        mouse_irq();
    }
    if (irq >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);
}

u64 rdtsc(void) {
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((u64)hi << 32) | lo;
}

// ------------------------------------------------------------------ panic

void panic(const char *fmt, ...) {
    cpu_cli();
    char msg[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    klog("PANIC: %s", msg);
    static u8 frame[SCR_W * SCR_H];
    Canvas c = { frame, SCR_W, SCR_H, 0, 0, SCR_W, SCR_H, false };
    g_clear(&c, C_BLUE);
    g_logo(&c, 24, 24, 3);
    g_text_big(&c, 90, 30, "Ziggurat stopped", C_WHITE, 2);
    int y = 90;
    const char *p = msg;
    while (*p && y < 400) {
        const char *nl = strchr(p, '\n');
        int n = nl ? (int)(nl - p) : (int)strlen(p);
        g_textn(&c, 24, y, p, n, C_WHITE, C_TRANSPARENT);
        y += 12;
        p += n + (nl ? 1 : 0);
    }
    g_text(&c, 24, 440, "Something went wrong inside the kernel. Restart the machine.", C_LTGRAY, C_TRANSPARENT);
    gfx_present(frame);
    for (;;) __asm__ volatile("hlt");
}

// ------------------------------------------------------------------ RTC

static u8 cmos(u8 reg) {
    outb(0x70, reg);
    return inb(0x71);
}

static int bcd(u8 v, bool binary) { return binary ? v : (v & 0x0F) + (v >> 4) * 10; }

void rtc_now(DateTime *dt) {
    // the clock is read a few times a second at most: every read is 14 port accesses
    static DateTime cache;
    static u64 cache_tick;
    static bool cached;
    if (cached && g_ticks - cache_tick < 250) { *dt = cache; return; }
    for (int i = 0; i < 100000 && (cmos(0x0A) & 0x80); i++) {}
    u8 sec = cmos(0x00), min = cmos(0x02), hour = cmos(0x04);
    u8 day = cmos(0x07), mon = cmos(0x08), year = cmos(0x09);
    u8 b = cmos(0x0B);
    bool binary = b & 0x04, h24 = b & 0x02, pm = hour & 0x80;
    hour &= 0x7F;
    dt->sec = bcd(sec, binary);
    dt->min = bcd(min, binary);
    dt->hour = bcd(hour, binary);
    if (!h24) {
        if (dt->hour == 12) dt->hour = 0;
        if (pm) dt->hour += 12;
    }
    dt->day = bcd(day, binary);
    dt->month = bcd(mon, binary);
    dt->year = 2000 + bcd(year, binary);
    cache = *dt; cache_tick = g_ticks; cached = true;
}

static bool leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static const int mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

u32 dt_to_stamp(const DateTime *dt) {
    u32 days = 0;
    for (int y = 2000; y < dt->year; y++) days += leap(y) ? 366 : 365;
    for (int m = 1; m < dt->month; m++) days += mdays[m - 1] + (m == 2 && leap(dt->year));
    days += dt->day - 1;
    return days * 86400u + dt->hour * 3600u + dt->min * 60u + dt->sec;
}

void stamp_to_dt(u32 s, DateTime *dt) {
    u32 days = s / 86400;
    s %= 86400;
    dt->hour = s / 3600;
    dt->min = (s / 60) % 60;
    dt->sec = s % 60;
    int y = 2000;
    for (;;) {
        u32 n = leap(y) ? 366 : 365;
        if (days < n) break;
        days -= n;
        y++;
    }
    dt->year = y;
    int m = 1;
    for (;;) {
        u32 n = mdays[m - 1] + (m == 2 && leap(y));
        if (days < n) break;
        days -= n;
        m++;
    }
    dt->month = m;
    dt->day = days + 1;
}

// ------------------------------------------------------------------ cpu / power

static void cpuid(u32 leaf, u32 *a, u32 *b, u32 *c, u32 *d) {
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(0));
}

void cpu_brand(char *out, usize cap) {
    u32 r[12], a, b, c, d;
    cpuid(0x80000000, &a, &b, &c, &d);
    if (a < 0x80000004) {
        cpuid(0, &a, &b, &c, &d);
        u32 v[3] = { b, d, c };
        char s[13];
        memcpy(s, v, 12);
        s[12] = 0;
        strlcpy(out, s, cap);
        return;
    }
    for (u32 i = 0; i < 3; i++) cpuid(0x80000002 + i, &r[i * 4], &r[i * 4 + 1], &r[i * 4 + 2], &r[i * 4 + 3]);
    char s[49];
    memcpy(s, r, 48);
    s[48] = 0;
    char *p = s;
    while (*p == ' ') p++;
    usize n = strlen(p);
    while (n && p[n - 1] == ' ') p[--n] = 0;
    strlcpy(out, p, cap);
}

void reboot(void) {
    cpu_cli();
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) {}
    outb(0x64, 0xFE);
    DescPtr z = { 0, 0 };
    __asm__ volatile("lidt %0; int3" :: "m"(z));
    for (;;) __asm__ volatile("hlt");
}

void poweroff(void) {
    outw(0x604, 0x2000);    // QEMU
    outw(0xB004, 0x2000);   // older QEMU, Bochs
    outw(0x4004, 0x3400);   // VirtualBox
    cpu_cli();
    for (;;) __asm__ volatile("hlt");
}
