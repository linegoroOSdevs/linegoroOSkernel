//ps.c or process status.c
// This program is a simple implementation of the "ps" command, which 
//lists the currently running processes in the system.
#include "syscall.h"
#include "task.h"

#include <stdio.h>

static const char *task_state_name(uint32_t state)
{
    switch (state) {
    case TASK_STATE_RUNNING:
        return "RUNNING.";
    case TASK_STATE_READY:
        return "READY.";
    case TASK_STATE_BLOCKED:
        return "BLOCKED.";
    case TASK_STATE_STOPPED:
        return "STOPPED.";
    case TASK_STATE_ZOMBIE: //zombie state is a state in which a process 
        return "ZOMBIE."; //has completed execution but still has an entry in the process table, 
                        //allowing the parent process to read its exit status.
    default:
        return "UNKNOWN!"; //if you seen this state, congratulations!, you found an error :(
        //and, that is not supposed to happen because it returns, a state that doesn't match any of, the defined states in,
        //case-return in "switch (state){.........}"
    }
}

int main(void)
{
    struct task_info tasks[TASK_MAX_PROCESSES];
    long result = SYS_TASK_LIST;
    __asm__ volatile ("syscall"
                      : "+a"(result)
                      : "D"(tasks)
                      : "rcx", "r11", "memory");

    if (result < 0 || result > (long)TASK_MAX_PROCESSES) {
        fprintf(stderr, "ps: process list failed (%ld)\n", result);
        return 1;
    }

    puts("PID    PPID   STATE    NAME");
    for (long i = 0; i < result; ++i) {
        printf("%-6llu %-6llu %-8s %s\n",
               (unsigned long long)tasks[i].pid,
               (unsigned long long)tasks[i].parent_pid,
               task_state_name(tasks[i].state),
               tasks[i].name);
    }
    return 0;
}
