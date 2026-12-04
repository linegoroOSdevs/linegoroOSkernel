#include "syscall.h"

#include "panic.h"
#include "process.h"
#include "task.h"
#include "vfs.h"

#include <stdbool.h>
#include <stddef.h>

#define IA32_EFER  0xC0000080u
#define IA32_STAR  0xC0000081u
#define IA32_LSTAR 0xC0000082u
#define IA32_FMASK 0xC0000084u

#define SYSCALL_EXIT_SENTINEL (-4096L)
#define AT_FDCWD (-100)
#define AT_SYMLINK_NOFOLLOW 0x100u
#define AT_EACCESS 0x200u
#define AT_EMPTY_PATH 0x1000u
#define LINUX_O_ACCMODE 0x3u
#define LINUX_O_WRONLY  0x1u
#define LINUX_O_RDWR    0x2u
#define LINUX_O_CREAT   0x40u
#define LINUX_O_EXCL    0x80u
#define LINUX_O_NOCTTY  0x100u
#define LINUX_O_TRUNC   0x200u
#define LINUX_O_APPEND  0x400u
#define LINUX_O_NONBLOCK 0x800u
#define LINUX_O_NOFOLLOW 0x20000u
#define LINUX_O_CLOEXEC 0x80000u
#define TCGETS 0x5401u
#define TIOCGPGRP 0x540Fu
#define TIOCSPGRP 0x5410u
#define TIOCGWINSZ 0x5413u
#define LINUX_F_DUPFD 0
#define LINUX_F_GETFD 1
#define LINUX_F_SETFD 2
#define LINUX_F_GETFL 3
#define LINUX_F_SETFL 4
#define LINUX_F_DUPFD_CLOEXEC 1030

#define NCCS 19

struct linux_termios {
    uint32_t input_flags;
    uint32_t output_flags;
    uint32_t control_flags;
    uint32_t local_flags;
    uint8_t line;
    uint8_t control_characters[NCCS];
};

struct linux_winsize {
    uint16_t rows;
    uint16_t columns;
    uint16_t x_pixels;
    uint16_t y_pixels;
};

struct linux_timespec {
    int64_t seconds;
    int64_t nanoseconds;
};

struct linux_iovec {
    uint64_t base;
    uint64_t length;
};

struct linux_stat {
    uint64_t device;
    uint64_t inode;
    uint64_t link_count;
    uint32_t mode;
    uint32_t uid;
    uint32_t gid;
    uint32_t pad;
    uint64_t special_device;
    int64_t size;
    int64_t block_size;
    int64_t blocks;
    struct linux_timespec access_time;
    struct linux_timespec modify_time;
    struct linux_timespec change_time;
    int64_t reserved[3];
};

struct linux_utsname {
    char system_name[65];
    char node_name[65];
    char release[65];
    char version[65];
    char machine[65];
    char domain_name[65];
};

static unsigned char syscall_stack[16384] __attribute__((aligned(16)));
uint64_t syscall_kernel_stack_top;
uint64_t syscall_user_rsp;

extern void syscall_entry(void);

_Static_assert(sizeof(struct syscall_frame) == 120,
               "syscall frame must match syscall_entry.asm");
_Static_assert(offsetof(struct syscall_frame, rax) == 96,
               "syscall frame RAX offset mismatch");
_Static_assert(offsetof(struct syscall_frame, rcx) == 104,
               "syscall frame RCX offset mismatch");
_Static_assert(offsetof(struct syscall_frame, r11) == 112,
               "syscall frame R11 offset mismatch");
_Static_assert(sizeof(struct linux_stat) == 144,
               "unexpected x86-64 stat layout");
_Static_assert(sizeof(struct linux_utsname) == 390,
               "unexpected x86-64 utsname layout");
_Static_assert(sizeof(struct linux_termios) == 36,
               "unexpected Linux termios layout");
_Static_assert(sizeof(struct linux_winsize) == 8,
               "unexpected Linux winsize layout");

static uint64_t read_msr(uint32_t msr)
{
    uint32_t low;
    uint32_t high;
    __asm__ volatile ("rdmsr"
                      : "=a"(low), "=d"(high)
                      : "c"(msr));
    return ((uint64_t)high << 32) | low;
}

static void write_msr(uint32_t msr, uint64_t value)
{
    __asm__ volatile ("wrmsr"
                      :
                      : "c"(msr), "a"((uint32_t)value),
                        "d"((uint32_t)(value >> 32)));
}

int syscall_init(void)
{
    uint64_t efer = read_msr(IA32_EFER);
    write_msr(IA32_EFER, efer | 1u);
    write_msr(IA32_STAR, (0x13ULL << 48) | (0x08ULL << 32));
    write_msr(IA32_LSTAR, (uint64_t)(uintptr_t)syscall_entry);
    write_msr(IA32_FMASK, (1ULL << 8) | (1ULL << 9) | (1ULL << 10));

    syscall_kernel_stack_top =
        (uint64_t)(uintptr_t)(syscall_stack + sizeof(syscall_stack));
    syscall_user_rsp = 0;
    return 0;
}

static bool user_range_valid(uint64_t address, uint64_t length)
{
    if (length == 0)
        return true;
    if (address < USER_BASE || address >= USER_END)
        return false;
    return length <= USER_END - address;
}

static long copy_user_string(uint64_t address, char *destination,
                             size_t capacity)
{
    for (size_t i = 0; i < capacity; ++i) {
        if (!user_range_valid(address + i, 1))
            return -14;
        destination[i] = *(const char *)(uintptr_t)(address + i);
        if (destination[i] == '\0')
            return 0;
    }
    return -36;
}

static long user_path(uint64_t address, int64_t dirfd, char *path)
{
    long result = copy_user_string(address, path, VFS_PATH_MAX);
    if (result != 0)
        return result;
    if (path[0] != '/' && dirfd != AT_FDCWD)
        return -20;
    return 0;
}

static long write_linux_stat(int fd, uint64_t user_address)
{
    if (!user_range_valid(user_address, sizeof(struct linux_stat)))
        return -14;

    struct vfs_stat source;
    if (vfs_stat_fd(fd, &source) != 0)
        return -9;

    struct linux_stat result = {0};
    result.device = 1;
    result.inode = source.inode;
    result.link_count = source.type == VFS_STAT_DIRECTORY ? 2 : 1;
    if (source.type == VFS_STAT_DIRECTORY)
        result.mode = 0040000 | source.mode;
    else if (source.type == VFS_STAT_DEVICE)
        result.mode = 0020000 | source.mode;
    else
        result.mode = 0100000 | source.mode;
    result.special_device = source.type == VFS_STAT_DEVICE ? 1 : 0;
    result.size = (int64_t)source.size;
    result.block_size = 4096;
    result.blocks = (int64_t)((source.size + 511) / 512);

    unsigned char *destination = (unsigned char *)(uintptr_t)user_address;
    const unsigned char *bytes = (const unsigned char *)&result;
    for (size_t i = 0; i < sizeof(result); ++i)
        destination[i] = bytes[i];
    return 0;
}

static long stat_path_to_user(const char *path, uint64_t user_address)
{
    if (!user_range_valid(user_address, sizeof(struct linux_stat)))
        return -14;

    struct vfs_stat source;
    if (vfs_stat_path(path, &source) != 0)
        return -2;

    struct linux_stat result = {0};
    result.device = 1;
    result.inode = source.inode;
    result.link_count = source.type == VFS_STAT_DIRECTORY ? 2 : 1;
    if (source.type == VFS_STAT_DIRECTORY)
        result.mode = 0040000 | source.mode;
    else if (source.type == VFS_STAT_DEVICE)
        result.mode = 0020000 | source.mode;
    else
        result.mode = 0100000 | source.mode;
    result.special_device = source.type == VFS_STAT_DEVICE ? 1 : 0;
    result.size = (int64_t)source.size;
    result.block_size = 4096;
    result.blocks = (int64_t)((source.size + 511) / 512);

    unsigned char *destination = (unsigned char *)(uintptr_t)user_address;
    const unsigned char *bytes = (const unsigned char *)&result;
    for (size_t i = 0; i < sizeof(result); ++i)
        destination[i] = bytes[i];
    return 0;
}

static long openat_syscall(struct syscall_frame *frame)
{
    char path[VFS_PATH_MAX];
    long path_result = user_path(frame->rsi, (int64_t)frame->rdi, path);
    if (path_result != 0)
        return path_result;

    uint32_t flags = (uint32_t)frame->rdx;
    const uint32_t supported_flags =
        LINUX_O_ACCMODE | LINUX_O_CREAT | LINUX_O_EXCL | LINUX_O_NOCTTY |
        LINUX_O_TRUNC | LINUX_O_APPEND | LINUX_O_NONBLOCK |
        LINUX_O_NOFOLLOW | LINUX_O_CLOEXEC;
    if ((flags & ~supported_flags) != 0)
        return -22;

    unsigned int vfs_flags;
    switch (flags & LINUX_O_ACCMODE) {
    case 0:
        vfs_flags = VFS_OPEN_READ;
        break;
    case LINUX_O_WRONLY:
        vfs_flags = VFS_OPEN_WRITE;
        break;
    case LINUX_O_RDWR:
        vfs_flags = VFS_OPEN_READ | VFS_OPEN_WRITE;
        break;
    default:
        return -22;
    }

    if ((flags & LINUX_O_CREAT) != 0)
        vfs_flags |= VFS_OPEN_CREATE;
    if ((flags & LINUX_O_EXCL) != 0)
        vfs_flags |= VFS_OPEN_EXCLUSIVE;
    if ((flags & LINUX_O_TRUNC) != 0)
        vfs_flags |= VFS_OPEN_TRUNCATE;
    if ((flags & LINUX_O_APPEND) != 0)
        vfs_flags |= VFS_OPEN_APPEND;
    if ((flags & LINUX_O_CLOEXEC) != 0)
        vfs_flags |= VFS_OPEN_CLOEXEC;
    if ((flags & LINUX_O_NONBLOCK) != 0)
        vfs_flags |= VFS_OPEN_NONBLOCK;

    int fd = vfs_open_path(path, vfs_flags);
    return fd < 0 ? -2 : fd;
}

static long fcntl_syscall(struct syscall_frame *frame)
{
    int fd = (int)frame->rdi;
    int command = (int)frame->rsi;
    unsigned int flags;

    switch (command) {
    case LINUX_F_DUPFD:
    case LINUX_F_DUPFD_CLOEXEC: {
        int minimum_fd = (int)frame->rdx;
        if (minimum_fd < 0)
            return -22;
        int new_fd = vfs_dup_min(fd, minimum_fd);
        if (new_fd < 0)
            return -9;
        if (command == LINUX_F_DUPFD_CLOEXEC &&
            vfs_set_descriptor_flags(new_fd, 1u) != 0) {
            vfs_close(new_fd);
            return -9;
        }
        return new_fd;
    }
    case LINUX_F_GETFD:
        return vfs_get_descriptor_flags(fd, &flags) == 0 ? (long)flags : -9;
    case LINUX_F_SETFD:
        return vfs_set_descriptor_flags(fd, (unsigned int)frame->rdx) == 0
                   ? 0
                   : -22;
    case LINUX_F_GETFL:
        return vfs_get_status_flags(fd, &flags) == 0 ? (long)flags : -9;
    case LINUX_F_SETFL:
        return vfs_set_status_flags(fd, (unsigned int)frame->rdx) == 0
                   ? 0
                   : -9;
    default:
        return -22;
    }
}

static long lseek_syscall(struct syscall_frame *frame)
{
    struct vfs_stat stat;
    if (vfs_stat_fd((int)frame->rdi, &stat) != 0)
        return -9;
    if (stat.type != VFS_STAT_FILE)
        return -29;

    size_t current;
    size_t size;
    if (vfs_get_offset((int)frame->rdi, &current) != 0 ||
        vfs_get_size((int)frame->rdi, &size) != 0)
        return -29;

    uint64_t base;
    if (frame->rdx == 0)
        base = 0;
    else if (frame->rdx == 1)
        base = current;
    else if (frame->rdx == 2)
        base = size;
    else
        return -22;

    int64_t delta = (int64_t)frame->rsi;
    uint64_t target;
    if (delta < 0) {
        uint64_t magnitude = (uint64_t)(-(delta + 1)) + 1;
        if (magnitude > base)
            return -22;
        target = base - magnitude;
    } else {
        if ((uint64_t)delta > VFS_FILE_MAX_SIZE - base)
            return -22;
        target = base + (uint64_t)delta;
    }

    if (vfs_seek((int)frame->rdi, (size_t)target) != 0)
        return -22;
    return (long)target;
}

static long ioctl_syscall(struct syscall_frame *frame)
{
    struct vfs_stat stat;
    if (vfs_stat_fd((int)frame->rdi, &stat) != 0)
        return -9;
    if (stat.type != VFS_STAT_DEVICE)
        return -25;

    if (frame->rsi == TCGETS) {
        if (!user_range_valid(frame->rdx, sizeof(struct linux_termios)))
            return -14;
        struct linux_termios termios = {
            .input_flags = 0x500u,
            .output_flags = 0x5u,
            .control_flags = 0x8BFu,
            .local_flags = 0x8A3Bu,
            .control_characters = {
                [0] = 3, [1] = 28, [2] = 127, [3] = 21,
                [4] = 4, [5] = 0, [6] = 1, [8] = 17,
                [9] = 19, [10] = 26, [12] = 18, [13] = 15,
                [14] = 23, [15] = 22
            }
        };
        *(struct linux_termios *)(uintptr_t)frame->rdx = termios;
        return 0;
    }

    if (frame->rsi == TIOCGWINSZ) {
        if (!user_range_valid(frame->rdx, sizeof(struct linux_winsize)))
            return -14;
        struct linux_winsize size = { .rows = 25, .columns = 80 };
        *(struct linux_winsize *)(uintptr_t)frame->rdx = size;
        return 0;
    }

    if (!user_range_valid(frame->rdx, sizeof(int32_t)))
        return -14;
    int32_t *value = (int32_t *)(uintptr_t)frame->rdx;
    if (frame->rsi == TIOCGPGRP) {
        uint64_t foreground = process_tty_foreground_pgrp();
        if (foreground > INT32_MAX)
            return -22;
        *value = (int32_t)foreground;
        return 0;
    }
    if (frame->rsi == TIOCSPGRP) {
        if (*value <= 0)
            return -22;
        return process_tty_set_foreground_pgrp((uint64_t)*value);
    }
    return -25;
}

static long writev_syscall(struct syscall_frame *frame)
{
    const uint64_t max_iovecs = 1024;
    uint64_t count = frame->rdx;
    if (count > max_iovecs)
        return -22;
    if (count == 0)
        return 0;
    if (!user_range_valid(frame->rsi,
                          count * sizeof(struct linux_iovec)))
        return -14;

    const struct linux_iovec *vectors =
        (const struct linux_iovec *)(uintptr_t)frame->rsi;
    uint64_t total = 0;
    for (uint64_t i = 0; i < count; ++i) {
        uint64_t length = vectors[i].length;
        if (length != 0 &&
            !user_range_valid(vectors[i].base, length))
            return total == 0 ? -14 : (long)total;

        long result = vfs_write((int)frame->rdi,
                                (const void *)(uintptr_t)vectors[i].base,
                                (size_t)length);
        if (result < 0)
            return total == 0 ? -9 : (long)total;
        total += (uint64_t)result;
        if ((uint64_t)result < length)
            break;
    }
    return (long)total;
}

long syscall_dispatch(struct syscall_frame *frame)
{
    if (frame == 0)
        return -14;

    switch (frame->rax) {
    case SYS_TASK_LIST: {
        struct task_info entries[TASK_MAX_PROCESSES];
        if (!user_range_valid(frame->rdi, sizeof(entries)))
            return -14;

        long count = process_list(entries, TASK_MAX_PROCESSES);
        if (count < 0)
            return count;

        struct task_info *destination =
            (struct task_info *)(uintptr_t)frame->rdi;
        for (long i = 0; i < count; ++i)
            destination[i] = entries[i];
        return count;
    }
    case SYS_PANICNOW:
        kernel_panic("panicNOW command invoked by user");
    case 32:
        {
            int fd = vfs_dup((int)frame->rdi);
            return fd < 0 ? -9 : fd;
        }
    case 33:
        {
            int fd = vfs_dup2((int)frame->rdi, (int)frame->rsi);
            return fd < 0 ? -9 : fd;
        }
    case 9:
        if ((frame->r10 & 0x20u) == 0)
            return -38;
        if (frame->r8 != UINT64_MAX)
            return -9;
        if (frame->r9 != 0)
            return -22;
        return process_mmap(frame->rdi, frame->rsi, frame->rdx,
                            frame->r10);
    case 10:
        return process_mprotect(frame->rdi, frame->rsi, frame->rdx);
    case 11:
        return process_munmap(frame->rdi, frame->rsi);
    case 12:
        return (long)process_brk(frame->rdi);
    case 13: {
        if (frame->r10 != sizeof(uint64_t))
            return -22;
        if ((frame->rsi != 0 &&
             !user_range_valid(frame->rsi,
                               sizeof(struct process_signal_action))) ||
            (frame->rdx != 0 &&
             !user_range_valid(frame->rdx,
                               sizeof(struct process_signal_action))))
            return -14;

        struct process_signal_action action;
        struct process_signal_action old_action;
        const struct process_signal_action *new_action = 0;
        if (frame->rsi != 0) {
            action = *(const struct process_signal_action *)(uintptr_t)
                frame->rsi;
            new_action = &action;
        }
        long result = process_signal_action((int)frame->rdi, new_action,
                                            frame->rdx != 0
                                                ? &old_action
                                                : 0);
        if (result != 0)
            return result;
        if (frame->rdx != 0)
            *(struct process_signal_action *)(uintptr_t)frame->rdx =
                old_action;
        return 0;
    }
    case 14: {
        if (frame->r10 != sizeof(uint64_t))
            return -22;
        if ((frame->rsi != 0 &&
             !user_range_valid(frame->rsi, sizeof(uint64_t))) ||
            (frame->rdx != 0 &&
             !user_range_valid(frame->rdx, sizeof(uint64_t))))
            return -14;

        uint64_t set = frame->rsi != 0
                           ? *(const uint64_t *)(uintptr_t)frame->rsi
                           : 0;
        uint64_t old_set;
        long result = process_signal_mask(
            frame->rsi == 0 ? -1 : (int)frame->rdi, set,
            frame->rdx != 0 ? &old_set : 0);
        if (result == 0 && frame->rdx != 0)
            *(uint64_t *)(uintptr_t)frame->rdx = old_set;
        return result;
    }
    case 15:
        return PROCESS_SIGRETURN_SENTINEL;
    case 16:
        return ioctl_syscall(frame);
    case 20:
        return writev_syscall(frame);
    case 72:
        return fcntl_syscall(frame);
    case 57:
        return process_fork(frame);
    case 59: {
        char path[VFS_PATH_MAX];
        long result = copy_user_string(frame->rdi, path, sizeof(path));
        if (result != 0)
            return result;
        return process_execve(path, frame->rsi, frame->rdx, frame);
    }
    case 61:
        if (frame->rsi != 0 &&
            !user_range_valid(frame->rsi, sizeof(uint32_t)))
            return -14;
        if (frame->r10 != 0 && !user_range_valid(frame->r10, 144))
            return -14;
        if ((frame->rdx & ~(1ULL | 2ULL | 8ULL)) != 0)
            return -22;
        return process_wait4((int64_t)frame->rdi, frame->rsi,
                            frame->rdx, frame->r10);
    case 62:
        return process_kill((int64_t)frame->rdi, (int)frame->rsi);
    case 109:
        return process_setpgid((int64_t)frame->rdi,
                               (int64_t)frame->rsi);
    case 110:
        return (long)process_getppid();
    case 111:
        return (long)process_getpgrp();
    case 112:
        return process_setsid();
    case 121:
        return process_getpgid((int64_t)frame->rdi);
    case 122:
        return process_getsid((int64_t)frame->rdi);
    case 234:
        if (frame->rdi != frame->rsi)
            return -3;
        return process_kill((int64_t)frame->rsi, (int)frame->rdx);
    case 3:
        return vfs_close((int)frame->rdi) == 0 ? 0 : -9;
    case 0: {
        if (!user_range_valid(frame->rsi, frame->rdx))
            return -14;
        long result = vfs_read((int)frame->rdi,
                               (void *)(uintptr_t)frame->rsi,
                               (size_t)frame->rdx);
        return result == -4 ? -4 : result < 0 ? -9 : result;
    }
    case 4:
    case 6: {
        char path[VFS_PATH_MAX];
        long result = copy_user_string(frame->rdi, path, sizeof(path));
        if (result != 0)
            return result;
        return stat_path_to_user(path, frame->rsi);
    }
    case 5:
        return write_linux_stat((int)frame->rdi, frame->rsi);
    case 1: {
        if (!user_range_valid(frame->rsi, frame->rdx))
            return -14;
        long result = vfs_write((int)frame->rdi,
                                (const void *)(uintptr_t)frame->rsi,
                                (size_t)frame->rdx);
        return result < 0 ? -9 : result;
    }
    case 8:
        return lseek_syscall(frame);
    case 21: {
        char path[VFS_PATH_MAX];
        long result = copy_user_string(frame->rdi, path, sizeof(path));
        if (result != 0)
            return result;
        if ((frame->rsi & ~7ULL) != 0)
            return -22;
        struct vfs_stat stat;
        if (vfs_stat_path(path, &stat) != 0)
            return -2;
        if ((frame->rsi & 1u) != 0 && (stat.mode & 0111u) == 0)
            return -13;
        return 0;
    }
    case 39:
        return (long)process_getpid();
    case 60:
        return SYSCALL_EXIT_SENTINEL;
    case 63: {
        if (!user_range_valid(frame->rdi, sizeof(struct linux_utsname)))
            return -14;
        struct linux_utsname name = {
            "linegoroOS", "localhost", "0.1", "test", "x86_64", "(none)"
        };
        unsigned char *destination =
            (unsigned char *)(uintptr_t)frame->rdi;
        const unsigned char *bytes = (const unsigned char *)&name;
        for (size_t i = 0; i < sizeof(name); ++i)
            destination[i] = bytes[i];
        return 0;
    }
    case 79: {
        if (!user_range_valid(frame->rdi, frame->rsi))
            return -14;
        int length = vfs_getcwd((char *)(uintptr_t)frame->rdi,
                                (size_t)frame->rsi);
        return length < 0 ? -34 : (long)frame->rdi;
    }
    case 80: {
        char path[VFS_PATH_MAX];
        long result = copy_user_string(frame->rdi, path, sizeof(path));
        if (result != 0)
            return result;
        return vfs_chdir(path) == 0 ? 0 : -2;
    }
    case 90: {
        char path[VFS_PATH_MAX];
        long result = copy_user_string(frame->rdi, path, sizeof(path));
        if (result != 0)
            return result;
        return vfs_chmod(path, (uint32_t)frame->rsi) == 0 ? 0 : -2;
    }
    case 102:
    case 107:
        return 0;
    case 104:
    case 108:
        return 0;
    case 127:
        if (frame->rsi != sizeof(uint64_t))
            return -22;
        if (!user_range_valid(frame->rdi, sizeof(uint64_t)))
            return -14;
        *(uint64_t *)(uintptr_t)frame->rdi = process_signal_pending();
        return 0;
    case 158:
        return process_arch_prctl((int)frame->rdi, frame->rsi);
    case 186:
        return (long)process_gettid();
    case 218:
        return process_set_tid_address(frame->rdi);
    case 231:
        return SYSCALL_EXIT_SENTINEL;
    case 257:
        return openat_syscall(frame);
    case 262: {
        uint32_t flags = (uint32_t)frame->r10;
        if ((flags & ~(AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH)) != 0)
            return -22;
        if (frame->rsi == 0 && (flags & AT_EMPTY_PATH) != 0)
            return write_linux_stat((int)frame->rdi, frame->rdx);

        char path[VFS_PATH_MAX];
        long result = user_path(frame->rsi, (int64_t)frame->rdi, path);
        if (result != 0)
            return result;
        return stat_path_to_user(path, frame->rdx);
    }
    case 269: {
        char path[VFS_PATH_MAX];
        long result = user_path(frame->rsi, (int64_t)frame->rdi, path);
        if (result != 0)
            return result;
        if ((frame->rdx & ~7ULL) != 0 ||
            (frame->r10 & ~(AT_EACCESS | AT_SYMLINK_NOFOLLOW)) != 0)
            return -22;
        struct vfs_stat stat;
        if (vfs_stat_path(path, &stat) != 0)
            return -2;
        if ((frame->rdx & 1u) != 0 && (stat.mode & 0111u) == 0)
            return -13;
        return 0;
    }
    default:
        return -38;
    }
}
