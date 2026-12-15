; stage2.asm - stage 2 loader (real mode, runs at 0x7E00).
;
;  1. reads the kernel header (LBA 17) and the kernel image after it, 32 KiB at a
;     time into a low buffer, and copies each piece to its load address above 1 MiB
;     with the BIOS block move (int 15h, ah=87h)
;  2. copies the BIOS 8x8 and 8x16 fonts
;  3. collects the E820 memory map
;  4. picks a 32-bit VBE linear framebuffer mode
;  5. identity-maps the first 4 GiB, enters long mode, zeroes the kernel .bss
;     and jumps to the kernel entry point
;
; Low memory:
;   0x0500  BootInfo (see kernel.h)       0x1000  page tables (to 0x6FFF)
;   0x7C00  stage 1   0x7E00 stage 2      0xA000  E820 entries
;   0xB000  VBE controller info           0xB200  VBE mode info
;   0xC000  8x8 font (2 KiB)              0xC800  8x16 font (4 KiB)
;   0x10000 disk buffer (32 KiB)          0x80000 boot stack top

bits 16
org 0x7E00

BOOTINFO    equ 0x0500
E820_BUF    equ 0xA000
VBE_CTRL    equ 0xB000
VBE_MODE    equ 0xB200
FONT8       equ 0xC000
FONT16      equ 0xC800
BUF_SEG     equ 0x1000
KERNEL_LBA  equ 17
FS_LBA      equ 4096
FS_COPY     equ 0x800000         ; where the file system image is preloaded

BI_MAGIC    equ 0
BI_E820N    equ 4
BI_E820A    equ 8
BI_FBADDR   equ 16
BI_PITCH    equ 24
BI_WIDTH    equ 28
BI_HEIGHT   equ 32
BI_BPP      equ 36
BI_KSTART   equ 40
BI_KEND     equ 48
BI_DRIVE    equ 56
BI_FONT8    equ 64
BI_FONT16   equ 72
BI_FSADDR   equ 80
BI_FSSIZE   equ 88

stage2:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov [drive], dl

    mov si, msg_loading
    call print

    mov di, BOOTINFO
    mov cx, 64
    xor ax, ax
    rep stosw

    ; A20 (the BIOS block move also does this, but be sure)
    in al, 0x92
    or al, 2
    and al, 0xFE
    out 0x92, al

    ; ---- kernel header ----
    mov word [dap_count], 1
    mov word [dap_off], 0
    mov word [dap_seg], BUF_SEG
    mov dword [dap_lba], KERNEL_LBA
    call read_disk
    push ds
    mov ax, BUF_SEG
    mov ds, ax
    cmp dword [0], 'ZIGG'
    jne .badmagic
    mov eax, [8]                ; load address (low 32 bits)
    mov ebx, [40]               ; sector count
    mov ecx, [24]               ; file size
    mov edx, [32]               ; memory size
    mov esi, [16]               ; entry point
    pop ds
    mov [kentry], esi
    mov [kload], eax
    mov [remaining], ebx
    mov [kfile], ecx
    mov [kmem], edx
    mov [dest], eax
    jmp .load
.badmagic:
    pop ds
    jmp err_magic

    ; ---- kernel image ----
.load:
    mov dword [cur_lba], KERNEL_LBA + 1
    call load_high

    ; ---- file system image (used when booting from a CD) ----
    mov word [dap_count], 1
    mov word [dap_off], 0
    mov word [dap_seg], BUF_SEG
    mov dword [dap_lba], FS_LBA
    call read_disk
    push ds
    mov ax, BUF_SEG
    mov ds, ax
    cmp dword [0], 'ZIGF'
    jne .nofs
    mov eax, [16]               ; payload length
    pop ds
    add eax, 24 + 511
    shr eax, 9
    cmp eax, 32768
    ja .fsdone
    mov [remaining], eax
    shl eax, 9
    mov [BOOTINFO + BI_FSSIZE], eax
    mov dword [BOOTINFO + BI_FSADDR], FS_COPY
    mov dword [dest], FS_COPY
    mov dword [cur_lba], FS_LBA
    call load_high
    jmp .fsdone
.nofs:
    pop ds
.fsdone:

    ; ---- BIOS fonts ----
    mov ax, 0x1130
    mov bh, 3                   ; 8x8, characters 0..127
    push ds
    push es
    int 0x10
    push es
    pop ds
    mov si, bp
    xor ax, ax
    mov es, ax
    mov di, FONT8
    mov cx, 1024
    rep movsb
    pop es
    pop ds

    mov ax, 0x1130
    mov bh, 4                   ; 8x8, characters 128..255
    push ds
    push es
    int 0x10
    push es
    pop ds
    mov si, bp
    xor ax, ax
    mov es, ax
    mov di, FONT8 + 1024
    mov cx, 1024
    rep movsb
    pop es
    pop ds

    mov ax, 0x1130
    mov bh, 6                   ; 8x16
    push ds
    push es
    int 0x10
    push es
    pop ds
    mov si, bp
    xor ax, ax
    mov es, ax
    mov di, FONT16
    mov cx, 4096
    rep movsb
    pop es
    pop ds
    mov dword [BOOTINFO + BI_FONT8], FONT8
    mov dword [BOOTINFO + BI_FONT16], FONT16

    ; ---- E820 memory map ----
    xor ebx, ebx
    mov di, E820_BUF
    xor bp, bp
.e820:
    mov eax, 0xE820
    mov edx, 0x534D4150
    mov ecx, 24
    mov dword [es:di + 20], 1
    int 0x15
    jc .e820done
    cmp eax, 0x534D4150
    jne .e820done
    jcxz .e820skip
    inc bp
    add di, 24
    cmp bp, 120
    jae .e820done
.e820skip:
    test ebx, ebx
    jnz .e820
.e820done:
    mov [BOOTINFO + BI_E820N], bp
    mov dword [BOOTINFO + BI_E820A], E820_BUF

    ; ---- VBE framebuffer ----
    mov di, VBE_CTRL
    mov dword [di], 'VBE2'
    mov ax, 0x4F00
    int 0x10
    cmp ax, 0x004F
    jne err_vbe

    mov si, modes
.trymode:
    mov ax, [si]
    test ax, ax
    jz err_vbe
    mov [want_w], ax
    mov ax, [si + 2]
    mov [want_h], ax
    push si
    call find_mode
    pop si
    cmp cx, 0xFFFF
    jne .gotmode
    add si, 4
    jmp .trymode
.gotmode:
    mov [best_mode], cx
    mov ax, 0x4F01
    mov di, VBE_MODE
    int 0x10
    mov eax, [VBE_MODE + 40]
    mov [BOOTINFO + BI_FBADDR], eax
    movzx eax, word [VBE_MODE + 16]
    mov [BOOTINFO + BI_PITCH], eax
    movzx eax, word [VBE_MODE + 18]
    mov [BOOTINFO + BI_WIDTH], eax
    movzx eax, word [VBE_MODE + 20]
    mov [BOOTINFO + BI_HEIGHT], eax
    movzx eax, byte [VBE_MODE + 25]
    mov [BOOTINFO + BI_BPP], eax
    movzx eax, byte [drive]
    mov [BOOTINFO + BI_DRIVE], eax
    mov dword [BOOTINFO + BI_MAGIC], 'BOOT'

    mov ax, 0x4F02
    mov bx, [best_mode]
    or bx, 0x4000               ; linear framebuffer
    int 0x10
    cmp ax, 0x004F
    jne err_vbe

    ; BIOS calls may have turned the A20 gate off again: make sure it is on
    call enable_a20

    ; ---- page tables: identity map 0..4 GiB with 2 MiB pages ----
    cli
    mov di, 0x1000
    mov cx, 0x3000
    xor ax, ax
    rep stosw
    mov dword [0x1000], 0x2003
    mov dword [0x2000], 0x3003
    mov dword [0x2008], 0x4003
    mov dword [0x2010], 0x5003
    mov dword [0x2018], 0x6003
    mov di, 0x3000
    xor eax, eax
    mov cx, 2048
.pd:
    mov ebx, eax
    or ebx, 0x83
    mov [di], ebx
    mov dword [di + 4], 0
    add eax, 0x200000
    add di, 8
    loop .pd

    ; ---- long mode ----
    mov al, 0xFF
    out 0xA1, al
    out 0x21, al
    lgdt [gdt_ptr]
    mov eax, cr4
    or eax, (1 << 5) | (1 << 9) | (1 << 10)   ; PAE, OSFXSR, OSXMMEXCPT
    mov cr4, eax
    mov eax, 0x1000
    mov cr3, eax
    mov ecx, 0xC0000080
    rdmsr
    or eax, 1 << 8
    wrmsr
    mov eax, cr0
    and eax, ~(1 << 2)          ; no x87 emulation
    or eax, 0x80000003          ; PG | MP | PE
    mov cr0, eax
    jmp 0x08:long_entry

; find_mode: [want_w] x [want_h] x 32 bpp with a linear framebuffer -> cx (0xFFFF if none)
find_mode:
    mov si, [VBE_CTRL + 14]
    mov ax, [VBE_CTRL + 16]
    mov fs, ax
.next:
    mov cx, [fs:si]
    cmp cx, 0xFFFF
    je .none
    add si, 2
    push si
    push cx
    push fs
    mov ax, 0x4F01
    mov di, VBE_MODE
    int 0x10
    pop fs
    pop cx
    pop si
    cmp ax, 0x004F
    jne .next
    test byte [VBE_MODE], 0x80
    jz .next
    cmp byte [VBE_MODE + 25], 32
    jne .next
    mov ax, [VBE_MODE + 18]
    cmp ax, [want_w]
    jne .next
    mov ax, [VBE_MODE + 20]
    cmp ax, [want_h]
    jne .next
    ret
.none:
    mov cx, 0xFFFF
    ret

; load_high: reads [remaining] sectors from [cur_lba] to linear address [dest]
load_high:
.loop:
    mov eax, [remaining]
    test eax, eax
    jz .done
    cmp eax, 64
    jbe .n
    mov eax, 64
.n:
    mov [chunk], ax
    mov [dap_count], ax
    mov word [dap_off], 0
    mov word [dap_seg], BUF_SEG
    mov ebx, [cur_lba]
    mov [dap_lba], ebx
    call read_disk
    mov eax, 0x10000
    mov [gdt87 + 16 + 2], ax
    shr eax, 16
    mov [gdt87 + 16 + 4], al
    mov [gdt87 + 16 + 7], ah
    mov eax, [dest]
    mov [gdt87 + 24 + 2], ax
    shr eax, 16
    mov [gdt87 + 24 + 4], al
    mov [gdt87 + 24 + 7], ah
    movzx ecx, word [chunk]
    shl ecx, 8
    mov si, gdt87
    mov ah, 0x87
    int 0x15
    jc err_move
    movzx eax, word [chunk]
    sub [remaining], eax
    add [cur_lba], eax
    shl eax, 9
    add [dest], eax
    jmp .loop
.done:
    ret

; read_disk: reads [dap_count] sectors at [dap_lba] to [dap_seg]:[dap_off].
; LBA extended read when the BIOS has it, otherwise one CHS read per sector.
read_disk:
    cmp byte [no_ext], 0
    jne .chs
    mov si, dap
    mov ah, 0x42
    mov dl, [drive]
    int 0x13
    jnc .ret
    mov byte [no_ext], 1
.chs:
    cmp byte [spt], 0
    jne .have_geo
    mov ah, 0x08
    mov dl, [drive]
    push es
    int 0x13
    pop es
    jc err_disk
    and cl, 0x3F
    mov [spt], cl
    inc dh
    mov [heads], dh
.have_geo:
    mov ax, [dap_count]
    mov [chs_left], ax
    mov eax, [dap_lba]
    mov [chs_lba], eax
    mov ax, [dap_seg]
    mov [chs_seg], ax
.sector:
    cmp word [chs_left], 0
    je .ret
    ; lba -> c/h/s
    mov eax, [chs_lba]
    xor edx, edx
    movzx ebx, byte [spt]
    div ebx                     ; eax = lba / spt, edx = sector - 1
    mov cl, dl
    inc cl
    xor edx, edx
    movzx ebx, byte [heads]
    div ebx                     ; eax = cylinder, edx = head
    mov dh, dl
    mov ch, al
    shl ah, 6
    or cl, ah
    push es
    mov bx, [chs_seg]
    mov es, bx
    mov bx, [dap_off]
    mov ax, 0x0201
    mov dl, [drive]
    int 0x13
    pop es
    jc err_disk
    inc dword [chs_lba]
    add word [chs_seg], 0x20
    dec word [chs_left]
    jmp .sector
.ret:
    ret

; enable_a20: BIOS, then the fast gate (port 0x92), then the keyboard controller
enable_a20:
    mov ax, 0x2401
    int 0x15
    in al, 0x92
    or al, 2
    and al, 0xFE
    out 0x92, al
    call .kbc_wait
    mov al, 0xD1
    out 0x64, al
    call .kbc_wait
    mov al, 0xDF
    out 0x60, al
    call .kbc_wait
    ret
.kbc_wait:
    mov cx, 0xFFFF
.kw:
    in al, 0x64
    test al, 2
    jz .kdone
    loop .kw
.kdone:
    ret

print:
    lodsb
    test al, al
    jz .done
    mov ah, 0x0E
    xor bx, bx
    int 0x10
    jmp print
.done:
    ret

err_disk:
    mov si, msg_disk
    jmp fatal
err_magic:
    mov si, msg_magic
    jmp fatal
err_move:
    mov si, msg_move
    jmp fatal
err_vbe:
    mov si, msg_vbe
fatal:
    call print
.h: hlt
    jmp .h

bits 64
default abs
long_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    xor ax, ax
    mov fs, ax
    mov gs, ax

    ; zero the kernel .bss
    mov edi, [kload]
    mov eax, [kfile]
    add rdi, rax
    mov ecx, [kmem]
    sub ecx, [kfile]
    xor eax, eax
    cld
    rep stosb

    mov eax, [kload]
    mov [BOOTINFO + BI_KSTART], rax
    mov ecx, [kmem]
    add rax, rcx
    mov [BOOTINFO + BI_KEND], rax

    mov rsp, 0x80000
    mov eax, [kentry]
    jmp rax

align 8
gdt:
    dq 0
    dq 0x00AF9A000000FFFF       ; 0x08 code64
    dq 0x00CF92000000FFFF       ; 0x10 data
gdt_end:
gdt_ptr:
    dw gdt_end - gdt - 1
    dd gdt

; descriptor table for int 15h ah=87h
align 8
gdt87:
    times 16 db 0
    dw 0xFFFF, 0                ; source
    db 0, 0x93, 0, 0
    dw 0xFFFF, 0                ; destination
    db 0, 0x93, 0, 0
    times 16 db 0

; preferred modes (the kernel draws at 640x480 and scales by a whole factor)
modes:
    dw 1280, 960
    dw 1920, 1440
    dw 1280, 1024
    dw 640, 480
    dw 800, 600
    dw 1024, 768
    dw 0

drive:      db 0
no_ext:     db 0
spt:        db 0
heads:      db 0
chs_left:   dw 0
chs_seg:    dw 0
chs_lba:    dd 0
want_w:     dw 0
want_h:     dw 0
best_mode:  dw 0
chunk:      dw 0
remaining:  dd 0
cur_lba:    dd 0
dest:       dd 0
kload:      dd 0
kfile:      dd 0
kmem:       dd 0
kentry:     dd 0

align 4
dap:        db 0x10, 0
dap_count:  dw 0
dap_off:    dw 0
dap_seg:    dw 0
dap_lba:    dq 0

msg_loading: db "ziggurat: loading", 13, 10, 0
msg_disk:    db "ziggurat: disk read error", 0
msg_magic:   db "ziggurat: no kernel on this disk", 0
msg_move:    db "ziggurat: BIOS block move failed", 0
msg_vbe:     db "ziggurat: no usable 32-bit graphics mode", 0

times 8192-($-$$) db 0
