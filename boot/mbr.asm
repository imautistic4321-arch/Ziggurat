; mbr.asm - stage 1. The BIOS loads this sector at 0x7C00 (from a hard disk,
; or from the CD's emulated hard disk). It reads stage 2 (LBA 1..16) to 0x7E00.
; Extended (LBA) reads first; plain CHS reads if the BIOS does not have them.

bits 16
org 0x7C00

STAGE2_SECTORS equ 16

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    cld
    mov [boot_drive], dl

    mov si, dap
    mov ah, 0x42
    mov dl, [boot_drive]
    int 0x13
    jnc .ok

    ; CHS: LBA 1..16 are cylinder 0, head 0, sectors 2..17
    mov ax, 0x0200 + STAGE2_SECTORS
    mov bx, 0x7E00
    mov cx, 0x0002
    xor dh, dh
    mov dl, [boot_drive]
    int 0x13
    jc .fail
.ok:
    mov dl, [boot_drive]
    jmp 0x0000:0x7E00

.fail:
    mov si, msg
.print:
    lodsb
    test al, al
    jz .halt
    mov ah, 0x0E
    xor bx, bx
    int 0x10
    jmp .print
.halt:
    hlt
    jmp .halt

boot_drive: db 0
msg:        db "ziggurat: cannot read stage 2", 0

align 4
dap:
    db 0x10, 0
    dw STAGE2_SECTORS
    dw 0x7E00, 0x0000
    dq 1

times 446-($-$$) db 0
; one partition covering the disk: 16 heads, 63 sectors, 37 cylinders.
; BIOSes that boot the CD read the disk geometry from here.
    db 0x80                     ; active
    db 0, 2, 0                  ; first: head 0, sector 2, cylinder 0
    db 0xDA                     ; type: non-filesystem data
    db 15, 63, 36               ; last: head 15, sector 63, cylinder 36
    dd 1                        ; first LBA
    dd 37 * 16 * 63 - 1         ; sectors
times 510-($-$$) db 0
dw 0xAA55
