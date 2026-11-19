bits 64
default rel

section .text
global syscall_entry
extern syscall_dispatch
extern process_schedule
extern syscall_kernel_stack_top
extern syscall_user_rsp
extern process_kernel_rsp
extern process_exit_status
extern user_enter_return

syscall_entry:
    mov [syscall_user_rsp], rsp
    mov rsp, [syscall_kernel_stack_top]
    and rsp, -16

    push r11
    push rcx
    push rax
    push rdi
    push rsi
    push rdx
    push r10
    push r8
    push r9
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15

    sub rsp, 8
    lea rdi, [rsp + 8]
    call syscall_dispatch
    mov rsi, rax
    lea rdi, [rsp + 8]
    call process_schedule
    add rsp, 8

    cmp rax, -4096
    je .process_exit
    cmp rax, -4095
    jne .restore_user
    mov rax, [rsp + 96]

.restore_user:
    mov rcx, [rsp + 104]
    mov r11, [rsp + 112]
    mov rdi, [rsp + 88]
    mov rsi, [rsp + 80]
    mov rdx, [rsp + 72]
    mov r10, [rsp + 64]
    mov r8,  [rsp + 56]
    mov r9,  [rsp + 48]
    mov rbx, [rsp + 40]
    mov rbp, [rsp + 32]
    mov r12, [rsp + 24]
    mov r13, [rsp + 16]
    mov r14, [rsp + 8]
    mov r15, [rsp]
    mov rsp, [syscall_user_rsp]
    o64 sysret

.process_exit:
    mov rsp, [process_kernel_rsp]
    mov rax, [process_exit_status]
    jmp user_enter_return
