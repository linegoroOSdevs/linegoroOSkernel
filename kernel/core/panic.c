#include "panic.h"

#include "bootitinit.h"

_Noreturn void kernel_panic(const char *message)
{
    __asm__ volatile ("cli" : : : "memory");
    bootitinit_fail("KERNEL PANIC");
    bootitinit_fail(message != 0 ? message : "unspecified failure");

    for (;;)
        __asm__ volatile ("hlt");
}
