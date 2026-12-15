// heap.c - the kernel heap. First fit over an explicit free list, with
// boundary sizes so neighbours merge on free. Every block records the task
// that owns it, so everything a program allocated goes away when it exits.
#include "kernel.h"

#define MAGIC   0x5A1661A7u
#define HDR     32
#define MIN_BLK 64

typedef struct Block {
    u64 size;           // whole block including the header
    u64 prev_size;      // size of the block before this one (0 for the first)
    u32 owner;
    u32 magic;
    u32 used;
    u32 pad;
    struct Block *next_free, *prev_free;    // only valid while free (overlap the payload)
} Block;

static u8 *heap_lo, *heap_hi;
static Block *free_head;
static u64 used_bytes, used_blocks;

static Block *next_of(Block *b) {
    u8 *n = (u8 *)b + b->size;
    return n < heap_hi ? (Block *)n : NULL;
}

static Block *prev_of(Block *b) {
    return b->prev_size ? (Block *)((u8 *)b - b->prev_size) : NULL;
}

static void fl_insert(Block *b) {
    b->used = 0;
    b->prev_free = NULL;
    b->next_free = free_head;
    if (free_head) free_head->prev_free = b;
    free_head = b;
}

static void fl_remove(Block *b) {
    if (b->prev_free) b->prev_free->next_free = b->next_free;
    else free_head = b->next_free;
    if (b->next_free) b->next_free->prev_free = b->prev_free;
}

void heap_init(BootInfo *bi) {
    E820Entry *e = (E820Entry *)bi->e820_addr;
    u64 kend = bi->kend;
    if (bi->fs_addr && bi->fs_addr + bi->fs_size > kend) kend = bi->fs_addr + bi->fs_size;
    kend = (kend + 0xFFFFF) & ~0xFFFFFull;
    u64 best_lo = 0, best_hi = 0;
    g_ram_bytes = 0;
    for (u32 i = 0; i < bi->e820_count; i++) {
        if (e[i].type != 1) continue;
        g_ram_bytes += e[i].len;
        u64 lo = e[i].base, hi = e[i].base + e[i].len;
        if (hi > 0xFFFFF000ull) hi = 0xFFFFF000ull;       // stay inside the identity map
        if (lo < kend) lo = kend;
        if (hi > lo && hi - lo > best_hi - best_lo) { best_lo = lo; best_hi = hi; }
    }
    if (best_hi - best_lo < (8u << 20)) panic("not enough memory (need at least 16 MB)");
    heap_lo = (u8 *)((best_lo + 15) & ~15ull);
    heap_hi = (u8 *)(best_hi & ~15ull);
    Block *b = (Block *)heap_lo;
    b->size = heap_hi - heap_lo;
    b->prev_size = 0;
    b->magic = MAGIC;
    b->owner = 0;
    free_head = NULL;
    fl_insert(b);
    klog("heap: %llu MB at %p", (u64)(heap_hi - heap_lo) >> 20, heap_lo);
}

static void *alloc(usize n, int owner) {
    if (n == 0) n = 1;
    u64 need = (n + HDR + 15) & ~15ull;
    if (need < MIN_BLK) need = MIN_BLK;
    u64 fl = irq_save();
    Block *b = free_head;
    while (b && b->size < need) b = b->next_free;
    if (!b) {
        irq_restore(fl);
        return NULL;
    }
    fl_remove(b);
    if (b->size - need >= MIN_BLK) {
        Block *r = (Block *)((u8 *)b + need);
        r->size = b->size - need;
        r->prev_size = need;
        r->magic = MAGIC;
        r->owner = 0;
        Block *after = next_of(r);
        if (after) after->prev_size = r->size;
        b->size = need;
        fl_insert(r);
    }
    b->used = 1;
    b->owner = owner;
    used_bytes += b->size;
    used_blocks++;
    irq_restore(fl);
    return (u8 *)b + HDR;
}

static Block *hdr(const void *p) {
    if (!p || (u8 *)p < heap_lo + HDR || (u8 *)p >= heap_hi) return NULL;
    Block *b = (Block *)((u8 *)p - HDR);
    if (b->magic != MAGIC || !b->used) return NULL;
    return b;
}

bool heap_valid(const void *p) { return hdr(p) != NULL; }

static Block *release(Block *b) {
    used_bytes -= b->size;
    used_blocks--;
    b->used = 0;
    Block *n = next_of(b);
    if (n && !n->used) {
        fl_remove(n);
        b->size += n->size;
        n->magic = 0;
    }
    Block *p = prev_of(b);
    if (p && !p->used) {
        fl_remove(p);
        p->size += b->size;
        b->magic = 0;
        b = p;
    }
    Block *after = next_of(b);
    if (after) after->prev_size = b->size;
    fl_insert(b);
    return b;
}

void kfree(void *p) {
    if (!p) return;
    u64 fl = irq_save();
    Block *b = hdr(p);
    if (b) release(b);
    else klog("kfree: bad pointer %p", p);
    irq_restore(fl);
}

static int cur_owner(void) { return g_cur ? g_cur->id : 0; }

void *kmalloc(usize n) { return alloc(n, cur_owner()); }
void *kmalloc_sys(usize n) { return alloc(n, 0); }

void *kcalloc(usize n) {
    void *p = kmalloc(n);
    if (p) memset(p, 0, n);
    return p;
}

void *kcalloc_sys(usize n) {
    void *p = kmalloc_sys(n);
    if (p) memset(p, 0, n);
    return p;
}

static void *realloc_as(void *p, usize n, int owner) {
    if (!p) return alloc(n, owner);
    Block *b = hdr(p);
    if (!b) return NULL;
    usize old = b->size - HDR;
    if (n <= old) return p;
    void *q = alloc(n, b->owner);
    if (!q) return NULL;
    memcpy(q, p, old);
    kfree(p);
    return q;
}

void *krealloc(void *p, usize n) { return realloc_as(p, n, cur_owner()); }
void *krealloc_sys(void *p, usize n) { return realloc_as(p, n, 0); }

void heap_set_owner(void *p, int owner) {
    Block *b = hdr(p);
    if (b) b->owner = owner;
}

void heap_free_owner(int owner) {
    if (owner <= 0) return;
    u64 fl = irq_save();
    Block *b = (Block *)heap_lo;
    while (b) {
        if (b->used && (int)b->owner == owner) b = release(b);
        b = next_of(b);
    }
    irq_restore(fl);
}

void heap_stats(u64 *total, u64 *used, u64 *blocks) {
    *total = heap_hi - heap_lo;
    *used = used_bytes;
    *blocks = used_blocks;
}
