; entry.asm - kernel entry, interrupt stubs, task switching and Clay trampolines.
;
; The kernel is built by a Windows-target gcc, so C uses the Microsoft x64
; convention: args in rcx, rdx, r8, r9, 32 bytes of shadow space, and
; rbx/rbp/rdi/rsi/r12-r15/xmm6-15 are callee-saved.

bits 64
default rel

section .text

global kentry
extern kmain
extern isr_dispatch

kentry:
    mov rsp, 0x80000
    xor rbp, rbp
    mov rcx, 0x500              ; BootInfo *
    sub rsp, 32
    call kmain
.hang:
    cli
    hlt
    jmp .hang

; ---------------------------------------------------------------- interrupts

%macro ISR_NOERR 1
isr%1:
    push 0
    push %1
    jmp isr_common
%endmacro

%macro ISR_ERR 1
isr%1:
    push %1
    jmp isr_common
%endmacro

ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_ERR   21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_ERR   29
ISR_ERR   30
ISR_NOERR 31
%assign i 32
%rep 16
ISR_NOERR %[i]
%assign i i+1
%endrep

isr_common:
    push rax
    push rcx
    push rdx
    push rbx
    push rbp
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    cld
    mov rbx, rsp                ; IntFrame *
    sub rsp, 512
    and rsp, -16
    fxsave [rsp]
    mov rcx, rbx
    sub rsp, 32
    call isr_dispatch
    add rsp, 32
    fxrstor [rsp]
    mov rsp, rbx
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdi
    pop rsi
    pop rbp
    pop rbx
    pop rdx
    pop rcx
    pop rax
    add rsp, 16                 ; vector + error code
    iretq

section .data
global isr_table
isr_table:
%assign i 0
%rep 48
    dq isr%[i]
%assign i i+1
%endrep

section .text

; ---------------------------------------------------------------- setjmp

; int k_setjmp(u64 buf[10])
global k_setjmp
k_setjmp:
    mov [rcx + 0], rbx
    mov [rcx + 8], rbp
    mov [rcx + 16], rdi
    mov [rcx + 24], rsi
    mov [rcx + 32], r12
    mov [rcx + 40], r13
    mov [rcx + 48], r14
    mov [rcx + 56], r15
    lea rdx, [rsp + 8]
    mov [rcx + 64], rdx
    mov rdx, [rsp]
    mov [rcx + 72], rdx
    xor eax, eax
    ret

; void k_longjmp(u64 buf[10], int value)
global k_longjmp
k_longjmp:
    mov eax, edx
    test eax, eax
    jnz .ok
    inc eax
.ok:
    mov rbx, [rcx + 0]
    mov rbp, [rcx + 8]
    mov rdi, [rcx + 16]
    mov rsi, [rcx + 24]
    mov r12, [rcx + 32]
    mov r13, [rcx + 40]
    mov r14, [rcx + 48]
    mov r15, [rcx + 56]
    mov rsp, [rcx + 64]
    jmp qword [rcx + 72]

; ---------------------------------------------------------------- tasks

; void ctx_switch(u64 *save_rsp, u64 new_rsp)
global ctx_switch
ctx_switch:
    push rbx
    push rbp
    push rdi
    push rsi
    push r12
    push r13
    push r14
    push r15
    mov [rcx], rsp
    mov rsp, rdx
    pop r15
    pop r14
    pop r13
    pop r12
    pop rsi
    pop rdi
    pop rbp
    pop rbx
    ret

; first code a new task runs (ctx_switch "returns" here)
global task_bootstrap
extern task_entry
task_bootstrap:
    and rsp, -16
    xor rbp, rbp
    sub rsp, 32
    call task_entry
.hang:
    hlt
    jmp .hang

; ---------------------------------------------------------------- Clay

; i64 clay_call(void *fn, i64 *args, int n)
; Clay functions take every argument as 8 bytes pushed left to right
; (the first argument ends up at the highest address) and the caller pops them.
global clay_call
clay_call:
    push rbx
    push rbp
    push rdi
    push rsi
    push r12
    push r13
    push r14
    push r15
    mov rbp, rsp
    and rsp, -16
    mov r12, rcx
    movsxd r8, r8d
    xor r9, r9
.push:
    cmp r9, r8
    jge .call
    push qword [rdx + r9 * 8]
    inc r9
    jmp .push
.call:
    call r12
    mov rsp, rbp
    pop r15
    pop r14
    pop r13
    pop r12
    pop rsi
    pop rdi
    pop rbp
    pop rbx
    ret

; called at every loop back-edge of Clay code when g_resched is set
global clay_tick_stub
extern task_check
clay_tick_stub:
    push rbp
    mov rbp, rsp
    and rsp, -16
    sub rsp, 32
    call task_check
    mov rsp, rbp
    pop rbp
    ret

; called from a Clay function prologue when the stack is nearly used up
global clay_overflow_stub
extern task_raise
clay_overflow_stub:
    and rsp, -16
    sub rsp, 32
    lea rcx, [msg_overflow]
    call task_raise
.hang:
    hlt
    jmp .hang

; what a declared-but-never-defined Clay function points to
global clay_undef_stub
clay_undef_stub:
    and rsp, -16
    sub rsp, 32
    lea rcx, [msg_undef]
    call task_raise
.hang:
    hlt
    jmp .hang

; a CPU fault in a task returns here (see arch.c)
global fault_resume_stub
extern task_fault_resume
fault_resume_stub:
    and rsp, -16
    sub rsp, 32
    call task_fault_resume
.hang:
    hlt
    jmp .hang

section .data
msg_overflow: db "stack overflow (recursion too deep?)", 0
msg_undef:    db "called a function that was declared but never defined", 0
