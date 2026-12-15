// kmain.c - bring the machine up, then become the window manager.
#include "kernel.h"

void kmain(BootInfo *boot) {
    static BootInfo info;
    info = *boot;                    // page 0 is unmapped below
    BootInfo *bi = &info;
    serial_init();
    klog("%s %s starting", OS_NAME, OS_VERSION);
    if (bi->magic != 0x544F4F42) panic("bad boot info");
    arch_init();
    paging_init();
    heap_init(bi);
    gfx_init(bi);
    task_init();
    input_init();
    sound_init();
    cpu_sti();
    fs_init();
    fs_set_boot_copy(bi->fs_addr, bi->fs_size);
    fs_load();
    clay_init();
    net_init();
    ac97_init();
    DateTime dt;
    rtc_now(&dt);
    k_srand(dt_to_stamp(&dt) ^ rdtsc());
    char cpu[64];
    cpu_brand(cpu, sizeof cpu);
    klog("cpu: %s, %llu MB RAM", cpu, g_ram_bytes >> 20);
    activity_init();
    bios_post(bi);
    wm_init();
    if (g_settings.startup != 1) shell_open("/Home");
    if (g_settings.startup != 0) games_open(0);
    wm_main();
}
