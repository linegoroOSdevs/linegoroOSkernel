#include <stddef.h>
#include "bootitinit.h"
#include "info.h"
 

static void pbl(const char *text) // use same that old print static void that is used in old kernel.c hello world well
//guess that recycling a code for a nature no a new code why? ctrl c and v it save time
{                                 // and rename it to pbl for Pre-BootLog (PBL) and use it in pbl_log() function
    size_t length = 0;
    while (text[length] != '\0')
        ++length;
    bootitinit_console_write(text, length);
}

void pbl_log(void) //pre boot log (PBL) is a log that is printed 
//before the bootitinit is started, and it is used to print the version of the kernel and bootitinit, and some other information, 
//and it is printed to the console using pbl() function
{
    pbl("linegoroOS has been booted!\n");
    pbl("start pbl.... (pbl)\n");
    pbl("bootitinit version (debug):\n");
    pbl(BOOTITINITVER "\n");
    pbl("kernel version/name (debug):\n");
    pbl(KERNELVER " name: " KERNELNAME "\n");
    pbl("bash are at ../bin/.. let's go!\n");
    pbl("no drivers for gpu yet runing on vga bios textmode\n");
    pbl("\n");
    pbl("ram limited to 1 GiB for now \n");
    pbl("end of Pre-BootLog (PBL) Handing control to bootitinit pls wait...\n");
}
