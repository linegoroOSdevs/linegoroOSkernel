#ifndef PROCESS_H
#define PROCESS_H

#include <stdint.h>

struct syscall_frame;
struct task_info;

#define PROCESS_SIGRETURN_SENTINEL (-4093L)

struct process_signal_action {
    uint64_t handler;
    uint64_t flags;
    uint64_t restorer;
    uint64_t mask;
};

#define USER_BASE 0x40000000ULL
#define USER_SIZE 0x01000000ULL
#define USER_END  (USER_BASE + USER_SIZE)

extern uint64_t process_kernel_rsp;
extern uint64_t process_exit_status;

int process_init(void);
int process_install_init(void);
long process_list(struct task_info *entries, uint64_t capacity);
long process_exec(const char *path);
long process_execve(const char *path, uint64_t argv_address,
                    uint64_t envp_address, struct syscall_frame *frame);
uint64_t process_brk(uint64_t requested);
long process_mmap(uint64_t address, uint64_t length, uint64_t protection,
                  uint64_t flags);
long process_munmap(uint64_t address, uint64_t length);
long process_mprotect(uint64_t address, uint64_t length,
                      uint64_t protection);
long process_fork(struct syscall_frame *frame);
long process_wait4(int64_t requested_pid, uint64_t status_address,
                   uint64_t options, uint64_t rusage_address);
long process_schedule(struct syscall_frame *frame, long syscall_result);
uint64_t process_getpid(void);
uint64_t process_gettid(void);
long process_set_tid_address(uint64_t address);
uint64_t process_getppid(void);
uint64_t process_getpgrp(void);
long process_getpgid(int64_t pid);
long process_setpgid(int64_t pid, int64_t pgrp);
long process_setsid(void);
long process_getsid(int64_t pid);
long process_arch_prctl(int code, uint64_t address);
uint64_t process_tty_foreground_pgrp(void);
long process_tty_set_foreground_pgrp(uint64_t pgrp);
long process_kill(int64_t pid, int signal);
long process_signal_group(uint64_t process_group, int signal);
int process_signal_action(int signal,
                          const struct process_signal_action *action,
                          struct process_signal_action *old_action);
long process_signal_mask(int how, uint64_t set, uint64_t *old_set);
uint64_t process_signal_pending(void);

#endif
