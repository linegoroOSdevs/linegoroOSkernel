//this is a main kernel

#include "bootitinit.h"
#include "memory.h"
#include "panic.h"
#include "PBL.h"
#include "process.h"
#include "tty.h"
#include "vfs.h"

static bool memory_allocator_check(void)
{
    size_t free_before = memory_free_pages();
    void *first = memory_alloc_page();
    if (first == 0)
        return false;
    void *second = memory_alloc_page();
    if (second == 0) {
        memory_free_page(first);
        return false;
    }

    bool valid = first != second &&
                 ((uintptr_t)first & (MEMORY_PAGE_SIZE - 1u)) == 0 &&
                 ((uintptr_t)second & (MEMORY_PAGE_SIZE - 1u)) == 0 &&
                 *(volatile unsigned char *)first == 0 &&
                 *(volatile unsigned char *)second == 0;
    int second_freed = memory_free_page(second);
    int first_freed = memory_free_page(first);
    bool invalid_frees_rejected =
        memory_free_page(first) != 0 &&
        memory_free_page((unsigned char *)first + 1) != 0;
    return valid && second_freed == 0 && first_freed == 0 &&
           invalid_frees_rejected && memory_free_pages() == free_before;
}

static const struct vfs_node_ops tty_operations = {
    .read = tty_read,
    .write = tty_write
};

void kmain(uint32_t multiboot_magic, uintptr_t multiboot_info)
{

    bootitinit_init();
    pbl_log();
    bootitinit_info("bootitinit: starting linegoroOS");
    bootitinit_warn("This is a test version of linegoroOS-A0.12 kernel.");
    bootitinit_info("Architecture: x86_64");
    bootitinit_log_cpu_info();
    bootitinit_log_cpu_type();
    bootitinit_info("DDR type: indev ");
    bootitinit_check("VGA text memory", bootitinit_check_vga());

    // Initialize memory management and check if it is ready by used memory_allocator_check() function
    bool memory_ready =
        memory_init(multiboot_magic, multiboot_info) == 0;
    if (memory_ready) {
        bootitinit_log_memory_info(
            (uint64_t)memory_total_pages() * MEMORY_PAGE_SIZE,
            (uint64_t)memory_free_pages() * MEMORY_PAGE_SIZE);
        memory_ready = memory_allocator_check();
    }
    if (!bootitinit_check("Physical page allocator",
                          memory_ready ? "ok" : "no"))
        kernel_panic("Physical page allocator PPA initialization failed");

    tty_init();
    bool linefs_ready = vfs_init() == 0;
    bool vfs_ready = linefs_ready;
    if (vfs_ready)
        vfs_ready = vfs_register_device("/dev/tty", &tty_operations, 0) == 0;

    int stdin_fd = -1;
    int stdout_fd = -1;
    int stderr_fd = -1;
    if (vfs_ready) {
        stdin_fd = vfs_open("/dev/tty", VFS_OPEN_READ);
        stdout_fd = vfs_open("/dev/tty", VFS_OPEN_WRITE);
        stderr_fd = vfs_open("/dev/tty", VFS_OPEN_WRITE);
        vfs_ready = stdin_fd == 0 && stdout_fd == 1 && stderr_fd == 2;
    }

    //and now it a if ........ return [x]_ready ? "ok" : "no" codes

    if (!bootitinit_check(LINEFS_NAME " RAM filesystem mounted",
                          linefs_ready ? "ok" : "no"))
        kernel_panic("Could not mount RFS (ramFS)");

    if (!bootitinit_check("TTY initialized",
                          vfs_ready ? "ok" : "no"))
        bootitinit_fail("Could not init the TTY now you in the void");

    bootitinit_info("TTY input: PS/2 keyboard polling"); //now it polling for input from the 
    //keyboard, but it is not yet implemented
    //it work! it show on vm and i can type it!
    bootitinit_info("TTY output: VGA text console");
    bool user_ready = process_init() == 0;
    if (user_ready)
        user_ready = process_install_init() == 0;
    if (!bootitinit_check("User-mode and syscall setup",
                          user_ready ? "ok" : "no"))
        kernel_panic("Could not init user mode/system-call");

    bootitinit_warn("Interactive GNU Bash has basic line input; terminal editing is limited");
    bootitinit_info("Starting static ELF64 /bin/init");
    long init_status = process_exec("/bin/init"); //exec the init process, 
    //this is the first user-mode process that runs after the kernel is initialized DO DONT CHANGE THIS pls :3
    if (!bootitinit_check("Ring 3 init process exited successfully",
                          init_status == 0 ? "ok" : "no"))
        bootitinit_fail("Init process ask your pc to go ring 3 but it failed");
    bootitinit_info("system initialization complete");

    for (;;)
        __asm__ volatile ("hlt");
}