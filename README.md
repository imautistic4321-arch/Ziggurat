# Ziggurat

A 64-bit operating system written from scratch in C and NASM, in the spirit of
TempleOS: one address space, a 640x480 256-color graphical desktop, and its own
language, **Clay**, a C dialect that is compiled straight to x86-64 machine code
inside the OS. The terminal speaks Clay, so the OS is programmable from the
first prompt.

## Run

    run.bat                 build and boot in QEMU
    python build.py         build ziggurat.img only
    python build.py fresh   rebuild the disk from scratch (erases /Home)

Needs nasm, gcc/ld (MinGW-w64), Python 3 and QEMU. The display is 640x480,
scaled 2x to a 1280x960 window. The mouse works without grabbing (VMware
absolute-pointer protocol, built into QEMU's PC machine). Sound comes from the
emulated PC speaker.

## Layout

    boot/mbr.asm       boot sector: loads stage 2
    boot/stage2.asm    VBE graphics mode, BIOS fonts, memory map, long mode, loads the kernel
    kernel/entry.asm   interrupt stubs, task switching, Clay trampolines
    kernel/arch.c      GDT/TSS/IDT, timer, CPU faults (a faulting task is stopped, not the OS)
    kernel/heap.c      allocator; every block records its owner task
    kernel/task.c      cooperative tasks (compiled loops yield, so nothing can freeze it)
    kernel/input.c     PS/2 keyboard and mouse, vmmouse
    kernel/gfx.c       palette, 8-bit canvases, drawing, fonts, 2x present
    kernel/wm.c        window manager, top bar, launcher menu, compositor
    kernel/term.c      terminal widget with scrollback and line editing
    kernel/shell.c     the terminal program: plain commands + Clay REPL
    kernel/edit.c      code editor with Clay highlighting, undo, find, F5 run
    kernel/clay.c      Clay compiler: lexer, parser and x86-64 code generator in one pass
    kernel/clay_lib.c  Clay's built-in functions (graphics, input, sound, files, math, strings)
    kernel/fs.c        ZigFS: in-memory file tree saved to disk (LBA 4096, 16 MB)
    kernel/ata.c       ATA PIO disk driver
    kernel/sound.c     PC speaker and a Music Macro Language player
    system/            files copied into the OS: Apps, Games, Demos, Docs, Home

## Disk

    LBA 0        boot sector
    LBA 1-16     stage 2
    LBA 17       kernel header ("ZIGGKRNL"), then the flat kernel image
    LBA 4096     ZigFS (16 MB)

/Apps, /Games, /Demos and /Docs are refreshed from `system/` on every build.
/Home is kept, so work done inside the OS survives rebuilds.

## Clay at a glance

    int Fib(int n) { return n < 2 ? n : Fib(n - 1) + Fib(n - 2); }
    "fib(20) = %d\n", Fib(20);          // a string statement prints itself

    Window("Ball", 320, 200);
    float x = 160, vx = 2;
    while (1) {
        x += vx;
        if (x < 10 || x > 310) vx = -vx;
        Clear(BLACK);
        Disc((int)x, 100, 10, ORANGE);
        Frame();