bits 64

section .text
global _start

_start:
    cmp qword [rsp], 2
    jne .run_tests
    mov rsi, [rsp + 16]
    cmp dword [rsi], 0x63657865
    jne .exec_arg_failure
    cmp dword [rsi + 4], 0x7365742d
    jne .exec_arg_failure
    cmp word [rsi + 8], 0x0074
    jne .exec_arg_failure
    mov rsi, [rsp + 32]
    cmp dword [rsi], 0x54534554
    jne .exec_env_failure
    cmp dword [rsi + 4], 0x6578653d
    jne .exec_env_failure
    cmp dword [rsi + 8], 0x00657663
    jne .exec_env_failure
    mov eax, 1
    mov edi, 1
    lea rsi, [rel exec_success_message]
    mov edx, exec_success_message_end - exec_success_message
    syscall
    mov eax, 59
    lea rdi, [rel hello_path]
    lea rsi, [rel hello_argv]
    lea rdx, [rel hello_envp]
    syscall
    mov eax, 1
    mov edi, 1
    lea rsi, [rel hello_exec_failure_message]
    mov edx, hello_exec_failure_message_end - hello_exec_failure_message
    syscall
    mov eax, 60
    mov edi, 1
    syscall
    ud2

.run_tests:
    mov eax, 186
    syscall
    cmp rax, 1
    jne .failure
    mov eax, 218
    lea rdi, [rel clear_tid_word]
    syscall
    cmp rax, 1
    jne .failure

    mov eax, 158
    mov edi, 0x1002
    lea rsi, [rel fs_base_marker]
    syscall
    test rax, rax
    jne .failure
    mov eax, 158
    mov edi, 0x1003
    lea rsi, [rel fs_base_observed]
    syscall
    test rax, rax
    jne .failure
    mov rax, [rel fs_base_observed]
    lea rdx, [rel fs_base_marker]
    cmp rax, rdx
    jne .failure

    mov eax, 257
    mov rdi, -100
    lea rsi, [rel init_path]
    xor edx, edx
    xor r10d, r10d
    syscall
    test rax, rax
    js .failure
    mov r12, rax

    mov eax, 5
    mov rdi, r12
    lea rsi, [rel stat_buffer]
    syscall
    test rax, rax
    jne .failure

    mov eax, 8
    mov rdi, r12
    xor esi, esi
    mov edx, 2
    syscall
    test rax, rax
    jle .failure

    mov eax, 8
    mov rdi, r12
    xor esi, esi
    xor edx, edx
    syscall
    test rax, rax
    jne .failure

    mov eax, 0
    mov rdi, r12
    lea rsi, [rel file_buffer]
    mov edx, 4
    syscall
    cmp rax, 4
    jne .failure

    mov eax, 3
    mov rdi, r12
    syscall
    test rax, rax
    jne .failure

    mov eax, 12
    xor edi, edi
    syscall
    test rax, rax
    jle .failure
    lea r13, [rax + 4096]
    mov eax, 12
    mov rdi, r13
    syscall
    cmp rax, r13
    jne .failure
    mov byte [r13], 0x5a

    mov eax, 9
    xor edi, edi
    mov esi, 4096
    mov edx, 3
    mov r10d, 0x22
    mov r8, -1
    xor r9d, r9d
    syscall
    test rax, rax
    js .failure
    mov r13, rax
    mov byte [r13], 0xa5

    mov eax, 10
    mov rdi, r13
    mov esi, 4096
    mov edx, 1
    syscall
    test rax, rax
    jne .failure
    mov eax, 10
    mov rdi, r13
    mov esi, 4096
    mov edx, 3
    syscall
    test rax, rax
    jne .failure

    mov eax, 11
    mov rdi, r13
    mov esi, 4096
    syscall
    test rax, rax
    jne .failure

    mov eax, 13
    mov edi, 10
    lea rsi, [rel sigusr1_action]
    xor edx, edx
    mov r10d, 8
    syscall
    test rax, rax
    jne .failure

    mov eax, 62
    mov edi, 1
    mov esi, 10
    syscall
    test rax, rax
    jne .failure
    cmp byte [rel signal_received], 1
    jne .failure

    mov eax, 57
    syscall
    test rax, rax
    js .failure
    jz .fork_child

    mov r14, rax
    mov eax, 61
    mov rdi, r14
    lea rsi, [rel wait_status]
    xor edx, edx
    xor r10d, r10d
    syscall
    cmp rax, r14
    jne .failure
    cmp dword [rel wait_status], 0
    jne .failure

    mov eax, 57
    syscall
    test rax, rax
    js .failure
    jz .signal_termination_child

    mov r14, rax
    mov eax, 61
    mov rdi, r14
    lea rsi, [rel signal_wait_status]
    xor edx, edx
    xor r10d, r10d
    syscall
    cmp rax, r14
    jne .failure
    cmp dword [rel signal_wait_status], 15
    jne .failure

    mov eax, 57
    syscall
    test rax, rax
    js .failure
    jz .job_control_child

    mov r14, rax
    mov eax, 61
    mov rdi, r14
    lea rsi, [rel job_control_status]
    mov edx, 2
    xor r10d, r10d
    syscall
    cmp rax, r14
    jne .failure
    cmp dword [rel job_control_status], 0x137f
    jne .failure

    mov eax, 62
    mov rdi, r14
    neg rdi
    mov esi, 18
    syscall
    test rax, rax
    jne .failure

    mov eax, 61
    mov rdi, r14
    lea rsi, [rel job_control_status]
    xor edx, edx
    xor r10d, r10d
    syscall
    cmp rax, r14
    jne .failure
    cmp dword [rel job_control_status], 0
    jne .failure

    mov eax, 1
    mov edi, 1
    lea rsi, [rel fork_parent_message]
    mov edx, fork_parent_message_end - fork_parent_message
    syscall
    jmp .fork_parent_done

.fork_child:
    mov eax, 1
    mov edi, 1
    lea rsi, [rel fork_child_message]
    mov edx, fork_child_message_end - fork_child_message
    syscall
    mov eax, 60
    xor edi, edi
    syscall
    ud2

.signal_termination_child:
    mov eax, 39
    syscall
    mov rdi, rax
    mov eax, 62
    mov esi, 15
    syscall
    ud2

.job_control_child:
    mov eax, 109
    xor edi, edi
    xor esi, esi
    syscall
    test rax, rax
    jne .failure
    mov eax, 39
    syscall
    neg rax
    mov rdi, rax
    mov eax, 62
    mov esi, 19
    syscall
    test rax, rax
    jne .failure
    mov eax, 60
    xor edi, edi
    syscall
    ud2

.fork_parent_done:
    mov eax, 1
    mov edi, 1
    lea rsi, [rel success_message]
    mov edx, success_message_end - success_message
    syscall
    mov eax, 59
    lea rdi, [rel init_path]
    lea rsi, [rel exec_argv]
    lea rdx, [rel exec_envp]
    syscall
    mov eax, 1
    mov edi, 1
    lea rsi, [rel exec_return_message]
    mov edx, exec_return_message_end - exec_return_message
    syscall
    jmp .failure

.exec_arg_failure:
    mov eax, 1
    mov edi, 1
    lea rsi, [rel exec_arg_failure_message]
    mov edx, exec_arg_failure_message_end - exec_arg_failure_message
    syscall
    jmp .failure

.exec_env_failure:
    mov eax, 1
    mov edi, 1
    lea rsi, [rel exec_env_failure_message]
    mov edx, exec_env_failure_message_end - exec_env_failure_message
    syscall
    jmp .failure

.failure:
    mov eax, 1
    mov edi, 1
    lea rsi, [rel failure_message]
    mov edx, failure_message_end - failure_message
    syscall
    mov eax, 60
    mov edi, 1
    syscall
    ud2

section .rodata
init_path: db "/bin/init", 0
hello_path: db "/bin/hello", 0
success_message: db "linegoroOS: VFS, memory, signals, FS-base, and TID passed", 10
success_message_end:
exec_success_message: db "linegoroOS: execve argv/envp passed", 10
exec_success_message_end:
hello_exec_failure_message: db "linegoroOS: could not exec musl hello", 10
hello_exec_failure_message_end:
exec_return_message: db "linegoroOS: execve returned unexpectedly", 10
exec_return_message_end:
exec_arg_failure_message: db "linegoroOS: execve argv mismatch", 10
exec_arg_failure_message_end:
exec_env_failure_message: db "linegoroOS: execve envp mismatch", 10
exec_env_failure_message_end:
fork_parent_message: db "linegoroOS: fork parent resumed", 10
fork_parent_message_end:
fork_child_message: db "linegoroOS: fork child ran", 10
fork_child_message_end:
failure_message: db "linegoroOS: syscall smoke test failed", 10
failure_message_end:

section .data
stat_buffer: times 144 db 0
file_buffer: times 4 db 0
wait_status: dd 0
signal_wait_status: dd 0
job_control_status: dd 0
sigusr1_action: dq sigusr1_handler, 4, 0, 0
signal_received: db 0
align 8
fs_base_marker: dq 0
fs_base_observed: dq 0
clear_tid_word: dd 1
exec_test_arg: db "exec-test", 0
exec_test_env: db "TEST=execve", 0
exec_argv: dq init_path, exec_test_arg, 0
exec_envp: dq exec_test_env, 0
hello_argv: dq hello_path, 0
hello_envp: dq 0

section .text
sigusr1_handler:
    cmp rdi, 10
    jne .wrong_signal
    test rsi, rsi
    jz .wrong_signal
    cmp dword [rsi], 10
    jne .wrong_signal
    cmp dword [rsi + 8], 0
    jne .wrong_signal
    test rdx, rdx
    jz .wrong_signal
    mov byte [rel signal_received], 1
    ret
.wrong_signal:
    mov byte [rel signal_received], 2
    ret
