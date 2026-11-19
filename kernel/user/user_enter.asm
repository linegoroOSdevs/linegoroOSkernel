bits 64
default rel

section .text
global user_enter
global user_enter_return
extern process_kernel_rsp
extern process_exit_status

user_enter:
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15
    mov [process_kernel_rsp], rsp

    mov ax, 0x1B
    mov ds, ax
    mov es, ax
    push qword 0x1B
    push rsi
    push qword 0x02
    push qword 0x23
    push rdi
    iretq

user_enter_return:
    mov rsp, [process_kernel_rsp]
    mov rax, [process_exit_status]
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rbx
    ret
