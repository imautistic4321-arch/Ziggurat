// task.c - cooperative multitasking. Tasks switch only when they yield, but
// compiled Clay code yields at every loop back-edge once the timer has set
// g_resched, so a runaway loop never freezes the system.
#include "kernel.h"

#define STACK_MARGIN (128 * 1024)

Task *g_cur;
volatile u8 g_resched;
volatile u64 g_idle_tsc;          // time spent halted, for the CPU meter
u64 g_stack_limit;

static Task tasks[MAX_TASKS];
static int next_id = 1;
static u8 fx_template[512] __attribute__((aligned(16)));

static void fxsave(u8 *p) { __asm__ volatile("fxsave (%0)" :: "r"(p) : "memory"); }
static void fxrstor(u8 *p) { __asm__ volatile("fxrstor (%0)" :: "r"(p) : "memory"); }

void task_init(void) {
    __asm__ volatile("fninit");
    u32 mxcsr = 0x1F80;
    __asm__ volatile("ldmxcsr %0" :: "m"(mxcsr));
    fxsave(fx_template);
    // the boot context becomes the system task (window manager)
    Task *t = &tasks[0];
    memset(t, 0, sizeof *t);
    t->id = next_id++;
    strlcpy(t->name, "System", sizeof t->name);
    t->state = TS_READY;
    t->system = true;
    t->fx_raw = kmalloc_sys(512 + 16);
    t->fx = (u8 *)(((u64)t->fx_raw + 15) & ~15ull);
    strlcpy(t->cwd, "/Home", sizeof t->cwd);
    g_cur = t;
    g_stack_limit = 0;
}

Task *task_create(const char *name, void (*entry)(void *), void *arg, Task *parent, usize stack) {
    Task *t = NULL;
    for (int i = 0; i < MAX_TASKS; i++)
        if (tasks[i].state == TS_FREE) { t = &tasks[i]; break; }
    if (!t) return NULL;
    if (!stack) stack = 1024 * 1024;
    u8 *st = kmalloc_sys(stack);
    u8 *fx = kmalloc_sys(512 + 16);
    if (!st || !fx) {
        kfree(st);
        kfree(fx);
        return NULL;
    }
    memset(t, 0, sizeof *t);
    t->id = next_id++;
    strlcpy(t->name, name, sizeof t->name);
    t->stack = st;
    t->stack_size = stack;
    t->fx_raw = fx;
    t->fx = (u8 *)(((u64)fx + 15) & ~15ull);
    memcpy(t->fx, fx_template, 512);
    t->parent = parent;
    t->parent_id = parent ? parent->id : 0;
    t->entry = entry;
    t->arg = arg;
    strlcpy(t->cwd, parent ? parent->cwd : "/Home", sizeof t->cwd);
    if (parent && parent->term) t->term = parent->term;
    u64 *sp = (u64 *)(((u64)st + stack) & ~15ull);
    *--sp = 0;                          // keeps the alignment task_bootstrap expects
    *--sp = (u64)task_bootstrap;        // ctx_switch returns here
    for (int i = 0; i < 8; i++) *--sp = 0;
    t->rsp = (u64)sp;
    t->state = TS_READY;
    return t;
}

void task_entry(void) {
    Task *t = g_cur;
    t->entry(t->arg);
    task_exit();
}

static bool runnable(Task *t) {
    if (t->state == TS_READY) return true;
    if (t->state == TS_SLEEP && g_ticks >= t->wake) {
        t->state = TS_READY;
        return true;
    }
    return false;
}

static void reap(void) {
    for (int i = 0; i < MAX_TASKS; i++) {
        Task *t = &tasks[i];
        if (t->state != TS_DEAD || t == g_cur) continue;
        kfree(t->stack);
        kfree(t->fx_raw);
        t->stack = NULL;
        t->state = TS_FREE;
    }
}

u64 g_switches;
static void switch_to(Task *next) {
    Task *prev = g_cur;
    if (next == prev) return;
    g_switches++;
    fxsave(prev->fx);
    g_cur = next;
    g_stack_limit = next->stack ? (u64)next->stack + STACK_MARGIN : 0;
    ctx_switch(&prev->rsp, next->rsp);
    fxrstor(g_cur->fx);
}

static Task *pick(void) {
    int start = (int)(g_cur - tasks);
    for (;;) {
        for (int i = 1; i <= MAX_TASKS; i++) {
            Task *t = &tasks[(start + i) % MAX_TASKS];
            if (runnable(t)) return t;
        }
        u64 t0 = rdtsc();
        __asm__ volatile("sti; hlt");
        g_idle_tsc += rdtsc() - t0;
    }
}

void task_yield(void) {
    g_resched = 0;
    reap();
    if (g_cur->state == TS_READY || g_cur->state == TS_SLEEP) switch_to(pick());
    if (g_cur->kill && !g_cur->system) task_exit();
}

void task_sleep(u64 ms) {
    g_cur->wake = g_ticks + ms;
    g_cur->state = TS_SLEEP;
    task_yield();
}

void task_wait_frame(void) {
    u64 frame = g_ticks * 60 / 1000;
    u64 wake = ((frame + 1) * 1000 + 59) / 60;
    if (g_cur->last_frame && g_cur->last_frame >= wake) wake = g_cur->last_frame + 16;
    g_cur->last_frame = wake;
    if (wake > g_ticks) task_sleep(wake - g_ticks);
    else task_yield();
}

void task_exit(void) {
    Task *t = g_cur;
    if (t->system) panic("system task tried to exit");
    klog("task %d '%s' exits", t->id, t->name);
    if (g_palette_task == t->id) gfx_default_palette();     // a program that recolored the screen gives it back
    Term *own = t->own_term ? t->term : NULL;
    if (t->gwin && t->gwin != t->win) win_close(t->gwin);
    if (t->win) win_close(t->win);
    t->win = NULL;
    t->gwin = NULL;
    for (int i = 0; i < MAX_TASKS; i++) {
        Task *o = &tasks[i];
        if (o->state == TS_FREE || o == t) continue;
        if (o->parent == t) o->parent = NULL;
        if (own && o->term == own) o->term = NULL;
    }
    t->term = NULL;
    heap_free_owner(t->id);
    t->state = TS_DEAD;
    wm_dirty();
    switch_to(pick());
    panic("dead task resumed");
}

void task_kill(int id) {
    Task *t = task_get(id);
    if (!t || t->system) return;
    t->kill = true;
    if (t == g_cur) task_exit();
    if (t->state == TS_SLEEP) t->state = TS_READY;
}

Task *task_get(int id) {
    for (int i = 0; i < MAX_TASKS; i++)
        if (tasks[i].id == id && (tasks[i].state == TS_READY || tasks[i].state == TS_SLEEP))
            return &tasks[i];
    return NULL;
}

Task *task_at(int i) {
    if (i < 0 || i >= MAX_TASKS) return NULL;
    Task *t = &tasks[i];
    return (t->state == TS_READY || t->state == TS_SLEEP) ? t : NULL;
}

int task_count(void) {
    int n = 0;
    for (int i = 0; i < MAX_TASKS; i++)
        if (tasks[i].state == TS_READY || tasks[i].state == TS_SLEEP) n++;
    return n;
}

void task_check(void) {
    Task *t = g_cur;
    if (t->brk) {
        t->brk = false;
        if (t->catch_buf) task_raise("interrupted (Ctrl+C)");
        task_exit();
    }
    if (g_resched) task_yield();
}

void task_raise(const char *msg) {
    strlcpy(g_cur->fault, msg, sizeof g_cur->fault);
    task_fault_resume();
    __builtin_unreachable();
}

void task_fault_resume(void) {
    Task *t = g_cur;
    if (t->catch_buf) {
        u64 *buf = t->catch_buf;
        t->catch_buf = NULL;
        k_longjmp(buf, 1);
    }
    Term *term = t->term;
    if (term) {
        term_color(term, C_RED, -1);
        term_printf(term, "\n%s stopped: %s\n", t->name, t->fault);
        term_color(term, C_BLUE, -1);
    }
    task_exit();
}
