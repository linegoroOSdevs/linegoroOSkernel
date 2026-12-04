#ifndef TASK_H
#define TASK_H

#include <stdint.h>

#define TASK_MAX_PROCESSES 4u
#define TASK_NAME_MAX 32u

enum task_state {
    TASK_STATE_RUNNING = 1,
    TASK_STATE_READY,
    TASK_STATE_BLOCKED,
    TASK_STATE_STOPPED,
    TASK_STATE_ZOMBIE
};

struct task_info {
    uint64_t pid;
    uint64_t parent_pid;
    uint32_t state;
    uint32_t reserved;
    char name[TASK_NAME_MAX];
};

#endif
