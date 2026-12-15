; hello.asm - x86-64 assembly on Ziggurat (NASM-style Intel syntax).
; Run it with:  run /Home/Code/hello.asm
;
; Call any built-in by name: arguments go in rdi, rsi, rdx, rcx, r8, r9,
; the result comes back in rax. The program starts at main and ends with ret.
; Everything runs in ring 0, so in/out, cli and hlt all work (careful!).

section .data
msg     db "Hello from assembly!", 10, 0
fmt     db "%d! = %d", 10, 0
done    db "counted down from 5 with a loop", 10, 0

section .text
main:
    lea rdi, [msg]
    call Print                  ; Print(msg)

    mov rbx, 1                  ; n
.next:
    mov rdi, rbx
    call factorial
    lea rdi, [fmt]
    mov rsi, rbx
    mov rdx, rax
    call Print                  ; Print("%d! = %d\n", n, n!)
    inc rbx
    cmp rbx, 10
    jle .next

    mov rcx, 5
.count:
    push rcx
    mov rdi, 440
    mov rsi, 60
    call Beep                   ; Beep(440, 60)
    pop rcx
    loop .count
    lea rdi, [done]
    call Print
    ret

; factorial(rdi) -> rax, recursive
factorial:
    cmp rdi, 1
    jg .recurse
    mov rax, 1
    ret
.recurse:
    push rdi
    dec rdi
    call factorial
    pop rdi
    imul rax, rdi
    ret
