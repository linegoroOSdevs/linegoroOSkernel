#ifndef SYSCALL_H
#define SYSCALL_H

#include <stdint.h>

#define SYS_TASK_LIST 0x7ffe
#define SYS_PANICNOW 0x7fff

struct syscall_frame {
    uint64_t r15;
    uint64_t r14;
    uint64_t r13;
    uint64_t r12;
    uint64_t rbp;
    uint64_t rbx;
    uint64_t r9;
    uint64_t r8;
    uint64_t r10;
    uint64_t rdx;
    uint64_t rsi;
    uint64_t rdi;
    uint64_t rax;
    uint64_t rcx;
    uint64_t r11;
};

int syscall_init(void);
long syscall_dispatch(struct syscall_frame *frame);

#endif
