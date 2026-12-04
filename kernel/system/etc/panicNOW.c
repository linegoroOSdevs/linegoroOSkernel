#include "syscall.h"

int main(void)
{
    long result = SYS_PANICNOW;
    __asm__ volatile ("syscall"
                      : "+a"(result)
                      :
                      : "rcx", "r11", "memory");
    return 1;
}