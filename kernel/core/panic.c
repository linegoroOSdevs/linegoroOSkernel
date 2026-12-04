#include "panic.h"

#include "bootitinit.h"
#include "keyboard.h"
#include <stddef.h>

static void panic_write(const char *text) //we use same old hello world print from old kernel.c but just renamed
{
    size_t length = 0;
    while (text[length] != '\0')
        ++length;
    bootitinit_console_write(text, length);
}

_Noreturn void kernel_panic(const char *message)
{
    __asm__ volatile ("cli" : : : "memory");

    panic_write("\n\n oops Kernel panic!! because: "); //now i felt bad for user seen this or 
    //who looked this panic message code

    panic_write(message != NULL ? message : "unspecified failure/unknown reason"); //now this is a panic message, 
    //or reason of panic, if the message is null, it will print "unspecified failure/unknown reason" instead.

    panic_write("\n\n you're well stuck in this panic until you reboot your computer! \n");
    panic_write("\n there are nothing to do end of panic we park cpu here.\n");

    keyboard_panic_blink();
}
