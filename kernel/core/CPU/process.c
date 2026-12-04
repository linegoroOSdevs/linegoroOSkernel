#include "process.h"

#include "bootitinit.h"
#include "syscall.h"
#include "task.h"
#include "vfs.h"

#include <stdbool.h>
#include <stddef.h>

#define PAGE_SIZE 4096
#define PAGE_TABLE_ENTRIES 512
#define USER_PAGE_COUNT (USER_SIZE / PAGE_SIZE)
#define USER_PAGE_TABLE_COUNT \
    ((USER_PAGE_COUNT + PAGE_TABLE_ENTRIES - 1) / PAGE_TABLE_ENTRIES)
#define PROCESS_COUNT TASK_MAX_PROCESSES
#define SIGNAL_COUNT 64
#define EXEC_MAX_ITEMS 32
#define EXEC_ARG_BYTES 16384
#define PAGE_PRESENT_WRITE_USER 0x7ULL
#define PAGE_PRESENT 0x1ULL
#define PAGE_WRITABLE 0x2ULL
#define PAGE_USER 0x4ULL
#define USER_STACK_RESERVE 0x40000ULL
#define SYSCALL_EXIT_SENTINEL (-4096L)
#define SYSCALL_WAIT_SENTINEL (-4094L)
#define SYSCALL_SWITCH_SENTINEL (-4095L)
#define SYSCALL_SIGRETURN_SENTINEL PROCESS_SIGRETURN_SENTINEL
#define SIGNAL_SIGKILL 9
#define SIGNAL_SIGSTOP 19
#define SIGNAL_SIGTSTP 20
#define SIGNAL_SIGTTIN 21
#define SIGNAL_SIGTTOU 22
#define SIGNAL_SIGCHLD 17
#define SIGNAL_SIGCONT 18
#define ARCH_SET_FS 0x1002
#define ARCH_GET_FS 0x1003
#define IA32_FS_BASE 0xC0000100u
#define SIGNAL_SA_RESTORER 0x04000000ULL
#define SIGNAL_SA_NOCLDSTOP 0x00000001ULL
#define SIGNAL_SA_SIGINFO 0x00000004ULL
#define SIGNAL_SA_RESTART 0x10000000ULL
#define SIGNAL_SA_NODEFER 0x40000000ULL
#define SIGNAL_SA_RESETHAND 0x80000000ULL
#define WAIT_NOHANG 1ULL
#define WAIT_UNTRACED 2ULL
#define WAIT_CONTINUED 8ULL
#define WAIT_STOPPED_STATUS 0x7FULL
#define WAIT_CONTINUED_STATUS 0xFFFFU
#define CLD_EXITED 1
#define CLD_KILLED 2
#define CLD_STOPPED 5
#define CLD_CONTINUED 6
#define SI_USER 0
#define ELF_PT_LOAD 1
#define ELF_PT_PHDR 6
#define ELF_PF_EXECUTE 1

struct elf64_header {
    unsigned char ident[16];
    uint16_t type;
    uint16_t machine;
    uint32_t version;
    uint64_t entry;
    uint64_t program_header_offset;
    uint64_t section_header_offset;
    uint32_t flags;
    uint16_t header_size;
    uint16_t program_header_entry_size;
    uint16_t program_header_count;
    uint16_t section_header_entry_size;
    uint16_t section_header_count;
    uint16_t section_name_index;
} __attribute__((packed));

struct elf64_program_header {
    uint32_t type;
    uint32_t flags;
    uint64_t offset;
    uint64_t virtual_address;
    uint64_t physical_address;
    uint64_t file_size;
    uint64_t memory_size;
    uint64_t alignment;
} __attribute__((packed));

struct loaded_elf {
    uint64_t entry;
    uint64_t program_header_address;
    uint16_t program_header_count;
    uint64_t heap_base;
};

struct exec_arguments {
    size_t argc;
    size_t envc;
    size_t bytes_used;
    uint32_t argv_offsets[EXEC_MAX_ITEMS];
    uint32_t env_offsets[EXEC_MAX_ITEMS];
    char strings[EXEC_ARG_BYTES];
};

struct linux_stack {
    uint64_t pointer;
    int32_t flags;
    uint32_t padding;
    uint64_t size;
};

struct linux_mcontext {
    uint64_t registers[23];
    uint64_t fpregs;
    uint64_t reserved[8];
};

struct linux_ucontext {
    uint64_t flags;
    uint64_t link;
    struct linux_stack stack;
    struct linux_mcontext machine_context;
    uint64_t signal_mask[16];
    unsigned char fpstate[512];
    uint64_t shadow_stack[4];
};

struct linux_siginfo {
    int32_t signal;
    int32_t error;
    int32_t code;
    int32_t padding;
    union {
        struct {
            int32_t pid;
            uint32_t uid;
            int32_t status;
            uint32_t padding;
            int64_t user_time;
            int64_t system_time;
        } child;
        unsigned char padding[112];
    } data;
};

struct linux_rt_signal_frame {
    uint64_t restorer;
    struct linux_ucontext context;
    struct linux_siginfo info;
};

struct process {
    bool used;
    bool runnable;
    bool exited;
    char name[TASK_NAME_MAX];
    uint64_t pid;
    uint64_t parent_pid;
    uint64_t process_group;
    uint64_t session_id;
    uint64_t fs_base;
    uint64_t clear_child_tid;
    uint64_t exit_status;
    uint64_t user_rsp;
    uint64_t heap_base;
    uint64_t program_break;
    int64_t wait_pid;
    uint64_t wait_status_address;
    uint64_t wait_rusage_address;
    uint64_t wait_options;
    bool waiting;
    bool stopped;
    bool continued;
    bool execed;
    bool stop_reported;
    int stop_signal;
    uint64_t pending_signals;
    uint64_t blocked_signals;
    unsigned int signal_frame_depth;
    int termination_signal;
    uint64_t signal_senders[SIGNAL_COUNT];
    int signal_codes[SIGNAL_COUNT];
    int signal_statuses[SIGNAL_COUNT];
    struct process_signal_action signal_actions[SIGNAL_COUNT];
    struct syscall_frame saved_frame;
    uint64_t page_directory[512] __attribute__((aligned(PAGE_SIZE)));
    uint64_t page_tables[USER_PAGE_TABLE_COUNT][PAGE_TABLE_ENTRIES]
        __attribute__((aligned(PAGE_SIZE)));
    unsigned char user_memory[USER_SIZE] __attribute__((aligned(PAGE_SIZE)));
    unsigned char mmap_page_bitmap[(USER_PAGE_COUNT + 7) / 8];
};

_Static_assert(sizeof(struct linux_mcontext) == 256,
               "unexpected x86-64 mcontext layout");
_Static_assert(sizeof(struct linux_ucontext) == 968,
               "unexpected x86-64 ucontext layout");
_Static_assert(sizeof(struct linux_siginfo) == 128,
               "unexpected Linux siginfo layout");
_Static_assert(sizeof(struct linux_rt_signal_frame) == 1104,
               "unexpected x86-64 RT signal frame layout");

_Static_assert(sizeof(struct elf64_header) == 64,
               "unexpected ELF64 header layout");
_Static_assert(sizeof(struct elf64_program_header) == 56,
               "unexpected ELF64 program header layout");

static struct process processes[PROCESS_COUNT]
    __attribute__((aligned(PAGE_SIZE)));
static unsigned char exec_staging_memory[USER_SIZE]
    __attribute__((aligned(PAGE_SIZE)));
static struct exec_arguments pending_exec_arguments;
static unsigned int current_process_index;
static uint64_t next_process_id = 2;
static uint64_t tty_foreground_process_group = 1;
static bool process_initialized;

static void notify_parent_job_event(struct process *child, int code);
static struct process *find_process_by_pid(uint64_t pid);

uint64_t process_kernel_rsp;
uint64_t process_exit_status;

extern uint64_t pml4[512];
extern uint64_t pdpt[512];
extern uint64_t syscall_user_rsp;
extern const unsigned char user_init_elf_start[];
extern const unsigned char user_init_elf_end[];
extern const unsigned char user_hello_elf_start[];
extern const unsigned char user_hello_elf_end[];
extern const unsigned char user_panicnow_elf_start[];
extern const unsigned char user_panicnow_elf_end[];
extern const unsigned char user_ps_elf_start[];
extern const unsigned char user_ps_elf_end[];
extern const unsigned char user_bash_elf_start[];
extern const unsigned char user_bash_elf_end[];
extern long user_enter(uint64_t entry, uint64_t stack);

static void reload_page_table(void)
{
    uint64_t cr3;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(cr3));
    __asm__ volatile ("mov %0, %%cr3" : : "r"(cr3) : "memory");
}

static struct process *current_process(void)
{
    return &processes[current_process_index];
}

static void activate_process(struct process *process)
{
    pdpt[1] = (uint64_t)(uintptr_t)process->page_directory |
              PAGE_PRESENT_WRITE_USER;
    uint32_t fs_base_low = (uint32_t)process->fs_base;
    uint32_t fs_base_high = (uint32_t)(process->fs_base >> 32);
    __asm__ volatile ("wrmsr"
                      :
                      : "c"(IA32_FS_BASE), "a"(fs_base_low),
                        "d"(fs_base_high));
    reload_page_table();
}

static bool mmap_page_in_use(size_t page)
{
    struct process *process = current_process();
    return (process->mmap_page_bitmap[page / 8] &
            (1u << (page % 8))) != 0;
}

static void set_mmap_page(size_t page, bool in_use)
{
    struct process *process = current_process();
    unsigned char mask = (unsigned char)(1u << (page % 8));
    if (in_use)
        process->mmap_page_bitmap[page / 8] |= mask;
    else
        process->mmap_page_bitmap[page / 8] &= (unsigned char)~mask;
}

static void set_user_page_permissions(struct process *process, size_t page,
                                      uint64_t protection)
{
    size_t table = page / PAGE_TABLE_ENTRIES;
    size_t entry = page % PAGE_TABLE_ENTRIES;
    uint64_t flags = PAGE_USER;
    if (protection != 0)
        flags |= PAGE_PRESENT;
    if ((protection & 2u) != 0)
        flags |= PAGE_WRITABLE;
    uint64_t physical =
        (uint64_t)(uintptr_t)(process->user_memory + page * PAGE_SIZE);
    process->page_tables[table][entry] = physical | flags;
}

static void set_process_name(struct process *process, const char *path)
{
    const char *name = path;
    for (const char *character = path; *character != '\0'; ++character) {
        if (*character == '/')
            name = character + 1;
    }

    size_t length = 0;
    while (length < TASK_NAME_MAX - 1u && name[length] != '\0') {
        process->name[length] = name[length];
        ++length;
    }
    process->name[length] = '\0';
    for (++length; length < TASK_NAME_MAX; ++length)
        process->name[length] = '\0';
}

static void initialize_page_tables(struct process *process)
{
    for (size_t table = 0; table < USER_PAGE_TABLE_COUNT; ++table) {
        process->page_directory[table] =
            (uint64_t)(uintptr_t)process->page_tables[table] |
            PAGE_PRESENT_WRITE_USER;
        for (size_t entry = 0; entry < PAGE_TABLE_ENTRIES; ++entry) {
            size_t page = table * PAGE_TABLE_ENTRIES + entry;
            if (page >= USER_PAGE_COUNT)
                break;
            set_user_page_permissions(process, page, 3);
        }
    }
}

int process_init(void)
{
    struct process *process = &processes[0];
    process->used = true;
    process->runnable = true;
    set_process_name(process, "kernel");
    process->pid = 1;
    process->parent_pid = 0;
    process->process_group = 1;
    process->session_id = 1;
    process->fs_base = 0;
    process->clear_child_tid = 0;
    tty_foreground_process_group = 1;
    current_process_index = 0;

    pml4[0] |= PAGE_PRESENT_WRITE_USER;
    initialize_page_tables(process);
    activate_process(process);
    reload_page_table();
    if (syscall_init() != 0)
        return -1;

    process_initialized = true;
    process->heap_base = USER_BASE;
    process->program_break = USER_BASE;
    return 0;
}

static int install_embedded_program(const char *path,
                                    const unsigned char *image,
                                    const unsigned char *image_end)
{
    size_t image_size =
        (size_t)((uintptr_t)image_end - (uintptr_t)image);
    if (image_size == 0)
        return -1;

    int fd = vfs_open(path,
                      VFS_OPEN_WRITE | VFS_OPEN_CREATE | VFS_OPEN_TRUNCATE);
    if (fd < 0)
        return -1;

    long written = vfs_write(fd, image, image_size);
    int close_result = vfs_close(fd);
    if (written != (long)image_size || close_result != 0)
        return -1;
    return vfs_chmod(path, 0755);
}

int process_install_init(void)
{
    if (install_embedded_program("/bin/init", user_init_elf_start,
                                 user_init_elf_end) != 0)
        return -1;
    if (install_embedded_program("/bin/hello", user_hello_elf_start,
                                 user_hello_elf_end) != 0)
        return -1;
    if (install_embedded_program("/bin/panicNOW", user_panicnow_elf_start,
                                 user_panicnow_elf_end) != 0)
        return -1;
    if (install_embedded_program("/bin/paincNOW", user_panicnow_elf_start,
                                 user_panicnow_elf_end) != 0)
        return -1;
    if (install_embedded_program("/bin/ps", user_ps_elf_start,
                                 user_ps_elf_end) != 0)
        return -1;
    return install_embedded_program("/bin/bash", user_bash_elf_start,
                                    user_bash_elf_end);
}

long process_list(struct task_info *entries, uint64_t capacity)
{
    if (!process_initialized)
        return -11;
    if (entries == 0 && capacity != 0)
        return -14;

    uint64_t count = 0;
    for (unsigned int i = 0; i < PROCESS_COUNT && count < capacity; ++i) {
        const struct process *process = &processes[i];
        if (!process->used)
            continue;

        struct task_info *entry = &entries[count++];
        entry->pid = process->pid;
        entry->parent_pid = process->parent_pid;
        entry->reserved = 0;
        if (process->exited)
            entry->state = TASK_STATE_ZOMBIE;
        else if (process->stopped)
            entry->state = TASK_STATE_STOPPED;
        else if (process->waiting)
            entry->state = TASK_STATE_BLOCKED;
        else if (i == current_process_index && process->runnable)
            entry->state = TASK_STATE_RUNNING;
        else
            entry->state = TASK_STATE_READY;

        for (size_t j = 0; j < TASK_NAME_MAX; ++j)
            entry->name[j] = process->name[j];
    }
    return (long)count;
}

static int read_exact(int fd, void *buffer, size_t count)
{
    long result = vfs_read(fd, buffer, count);
    return result >= 0 && (size_t)result == count ? 0 : -1;
}

static void reset_exec_arguments(void)
{
    pending_exec_arguments.argc = 0;
    pending_exec_arguments.envc = 0;
    pending_exec_arguments.bytes_used = 0;
}

static long append_exec_string(struct exec_arguments *arguments,
                               const char *source, size_t length,
                               uint32_t *offset)
{
    if (length > EXEC_ARG_BYTES - arguments->bytes_used)
        return -7;
    *offset = (uint32_t)arguments->bytes_used;
    for (size_t i = 0; i < length; ++i)
        arguments->strings[arguments->bytes_used + i] = source[i];
    arguments->bytes_used += length;
    return 0;
}

static long append_user_exec_string(struct process *process,
                                    uint64_t address,
                                    struct exec_arguments *arguments,
                                    uint32_t *offset)
{
    if (address < USER_BASE || address >= USER_END)
        return -14;

    size_t available = (size_t)(USER_END - address);
    size_t start = arguments->bytes_used;
    for (size_t i = 0; i < available; ++i) {
        if (start + i >= EXEC_ARG_BYTES)
            return -7;
        char character =
            (char)process->user_memory[address - USER_BASE + i];
        arguments->strings[start + i] = character;
        if (character == '\0') {
            *offset = (uint32_t)start;
            arguments->bytes_used += i + 1;
            return 0;
        }
    }
    return -14;
}

static long append_exec_argument(struct exec_arguments *arguments,
                                const char *source, size_t capacity,
                                uint32_t *offset)
{
    size_t length = 0;
    while (length < capacity && source[length] != '\0')
        ++length;
    if (length == capacity)
        return -7;
    return append_exec_string(arguments, source, length + 1, offset);
}

static long collect_exec_vector(struct process *process, uint64_t vector,
                                struct exec_arguments *arguments,
                                uint32_t *offsets, size_t *count)
{
    *count = 0;
    if (vector == 0)
        return 0;

    for (size_t i = 0; i <= EXEC_MAX_ITEMS; ++i) {
        uint64_t slot = vector + i * sizeof(uint64_t);
        if (slot < USER_BASE || slot > USER_END - sizeof(uint64_t))
            return -14;

        uint64_t string_address = 0;
        for (size_t byte = 0; byte < sizeof(uint64_t); ++byte)
            string_address |=
                (uint64_t)process->user_memory[slot - USER_BASE + byte]
                << (byte * 8);
        if (string_address == 0) {
            *count = i;
            return 0;
        }
        if (i == EXEC_MAX_ITEMS)
            return -7;

        long result = append_user_exec_string(process, string_address,
                                              arguments, &offsets[i]);
        if (result != 0)
            return result;
    }
    return -7;
}

static long collect_exec_arguments(struct process *process,
                                   uint64_t argv_address,
                                   uint64_t envp_address)
{
    reset_exec_arguments();
    long result = collect_exec_vector(process, argv_address,
                                      &pending_exec_arguments,
                                      pending_exec_arguments.argv_offsets,
                                      &pending_exec_arguments.argc);
    if (result != 0)
        return result;
    return collect_exec_vector(process, envp_address,
                               &pending_exec_arguments,
                               pending_exec_arguments.env_offsets,
                               &pending_exec_arguments.envc);
}

static int load_elf(int fd, size_t file_size, struct loaded_elf *image,
                    unsigned char *destination)
{
    struct elf64_header header;
    if (file_size < sizeof(header) ||
        read_exact(fd, &header, sizeof(header)) != 0)
        return -1;

    if (header.ident[0] != 0x7F || header.ident[1] != 'E' ||
        header.ident[2] != 'L' || header.ident[3] != 'F' ||
        header.ident[4] != 2 || header.ident[5] != 1 ||
        header.ident[6] != 1 || header.type != 2 ||
        header.machine != 0x3E || header.version != 1 ||
        header.header_size != sizeof(header) ||
        header.program_header_entry_size !=
            sizeof(struct elf64_program_header) ||
        header.program_header_count == 0 ||
        header.program_header_count > 32 ||
        header.program_header_offset > file_size ||
        header.program_header_count >
            (file_size - header.program_header_offset) /
                sizeof(struct elf64_program_header))
        return -1;

    for (size_t i = 0; i < USER_SIZE; ++i)
        destination[i] = 0;

    bool has_load_segment = false;
    bool entry_is_executable = false;
    uint64_t highest_address = USER_BASE;
    uint64_t program_header_address = 0;
    for (uint16_t i = 0; i < header.program_header_count; ++i) {
        uint64_t offset = header.program_header_offset +
                          (uint64_t)i *
                              sizeof(struct elf64_program_header);
        if (vfs_seek(fd, (size_t)offset) != 0)
            return -1;

        struct elf64_program_header segment;
        if (read_exact(fd, &segment, sizeof(segment)) != 0)
            return -1;
        if (segment.type == ELF_PT_PHDR) {
            program_header_address = segment.virtual_address;
            continue;
        }
        if (segment.type != ELF_PT_LOAD)
            continue;
        if (segment.memory_size == 0 && segment.file_size == 0)
            continue;

        if (segment.memory_size < segment.file_size ||
            segment.virtual_address < USER_BASE ||
            segment.virtual_address > USER_END ||
            segment.memory_size > USER_END - segment.virtual_address ||
            segment.offset > file_size ||
            segment.file_size > file_size - segment.offset)
            return -1;

        has_load_segment = true;
        uint64_t segment_end =
            segment.virtual_address + segment.memory_size;
        uint64_t program_header_size =
            (uint64_t)header.program_header_count *
            sizeof(struct elf64_program_header);
        if (program_header_address == 0 &&
            header.program_header_offset >= segment.offset) {
            uint64_t header_offset =
                header.program_header_offset - segment.offset;
            if (header_offset <= segment.file_size &&
                program_header_size <= segment.file_size - header_offset)
                program_header_address =
                    segment.virtual_address + header_offset;
        }
        if (segment_end > highest_address)
            highest_address = segment_end;
        if ((segment.flags & ELF_PF_EXECUTE) != 0 &&
            header.entry >= segment.virtual_address &&
            header.entry < segment_end)
            entry_is_executable = true;

        if (vfs_seek(fd, (size_t)segment.offset) != 0)
            return -1;
        size_t destination_offset =
            (size_t)(segment.virtual_address - USER_BASE);
        if (read_exact(fd, destination + destination_offset,
                       (size_t)segment.file_size) != 0)
            return -1;
    }

    if (!has_load_segment || !entry_is_executable)
        return -1;
    image->heap_base = (highest_address + PAGE_SIZE - 1) &
                       ~((uint64_t)PAGE_SIZE - 1);
    if (image->heap_base >= USER_END - USER_STACK_RESERVE)
        return -1;
    image->entry = header.entry;
    image->program_header_address = program_header_address;
    image->program_header_count = header.program_header_count;
    return 0;
}

static int build_initial_stack(const char *path, const struct loaded_elf *image,
                               const struct exec_arguments *arguments,
                               unsigned char *memory,
                               uint64_t *stack_pointer)
{
    uint64_t argv_addresses[EXEC_MAX_ITEMS];
    uint64_t env_addresses[EXEC_MAX_ITEMS];
    size_t path_length = 0;
    while (path_length < VFS_PATH_MAX && path[path_length] != '\0')
        ++path_length;
    if (path_length == VFS_PATH_MAX)
        return -1;
    ++path_length;

    size_t cursor = USER_SIZE;
    cursor -= 16;
    size_t random_offset = cursor;
    uint64_t timestamp;
    uint32_t timestamp_high;
    uint32_t timestamp_low;
    __asm__ volatile ("rdtsc"
                      : "=a"(timestamp_low), "=d"(timestamp_high));
    timestamp = ((uint64_t)timestamp_high << 32) | timestamp_low;
    for (size_t i = 0; i < 16; ++i) {
        memory[random_offset + i] = (unsigned char)timestamp;
        timestamp = (timestamp >> 7) ^ (timestamp << 9) ^
                    (0x9e3779b97f4a7c15ULL + i);
    }

    if (path_length > cursor)
        return -1;
    cursor -= path_length;
    size_t path_offset = cursor;
    for (size_t i = 0; i < path_length; ++i)
        memory[path_offset + i] = (unsigned char)path[i];

    for (size_t i = 0; i < arguments->argc; ++i) {
        size_t offset = arguments->argv_offsets[i];
        size_t length = 0;
        while (offset + length < arguments->bytes_used &&
               arguments->strings[offset + length] != '\0')
            ++length;
        if (offset + length >= arguments->bytes_used ||
            length + 1 > cursor)
            return -1;
        ++length;
        cursor -= length;
        for (size_t byte = 0; byte < length; ++byte)
            memory[cursor + byte] = arguments->strings[offset + byte];
        argv_addresses[i] = USER_BASE + cursor;
    }

    for (size_t i = 0; i < arguments->envc; ++i) {
        size_t offset = arguments->env_offsets[i];
        size_t length = 0;
        while (offset + length < arguments->bytes_used &&
               arguments->strings[offset + length] != '\0')
            ++length;
        if (offset + length >= arguments->bytes_used ||
            length + 1 > cursor)
            return -1;
        ++length;
        cursor -= length;
        for (size_t byte = 0; byte < length; ++byte)
            memory[cursor + byte] = arguments->strings[offset + byte];
        env_addresses[i] = USER_BASE + cursor;
    }

    cursor &= ~(size_t)15;

    const uint64_t auxv[][2] = {
        {3, image->program_header_address},
        {4, sizeof(struct elf64_program_header)},
        {5, image->program_header_count},
        {6, PAGE_SIZE},
        {7, 0},
        {8, 0},
        {9, image->entry},
        {11, 0},
        {12, 0},
        {13, 0},
        {14, 0},
        {23, 0},
        {25, USER_BASE + random_offset},
        {31, USER_BASE + path_offset},
        {0, 0}
    };
    size_t word_count = 3 + arguments->argc + arguments->envc +
                        (sizeof(auxv) / sizeof(auxv[0])) * 2;
    size_t stack_size = word_count * sizeof(uint64_t);
    if (cursor < stack_size)
        return -1;
    cursor = (cursor - stack_size) & ~(size_t)15;
    if (cursor < image->heap_base - USER_BASE)
        return -1;

    uint64_t *stack = (uint64_t *)(void *)(memory + cursor);
    size_t word = 0;
    stack[word++] = arguments->argc;
    for (size_t i = 0; i < arguments->argc; ++i)
        stack[word++] = argv_addresses[i];
    stack[word++] = 0;
    for (size_t i = 0; i < arguments->envc; ++i)
        stack[word++] = env_addresses[i];
    stack[word++] = 0;
    for (size_t i = 0; i < sizeof(auxv) / sizeof(auxv[0]); ++i) {
        stack[word++] = auxv[i][0];
        stack[word++] = auxv[i][1];
    }

    *stack_pointer = USER_BASE + cursor;
    return 0;
}

static void install_exec_image(struct process *process,
                               const struct loaded_elf *image)
{
    for (size_t i = 0; i < USER_SIZE; ++i)
        process->user_memory[i] = exec_staging_memory[i];
    for (size_t i = 0; i < sizeof(process->mmap_page_bitmap); ++i)
        process->mmap_page_bitmap[i] = 0;
    for (size_t page = 0; page < USER_PAGE_COUNT; ++page)
        set_user_page_permissions(process, page, 3);

    process->heap_base = image->heap_base;
    process->program_break = image->heap_base;
    process->clear_child_tid = 0;
    process->fs_base = 0;
    uint32_t fs_base_low = 0;
    uint32_t fs_base_high = 0;
    __asm__ volatile ("wrmsr"
                      :
                      : "c"(IA32_FS_BASE), "a"(fs_base_low),
                        "d"(fs_base_high));
    process->execed = true;
    process->pending_signals = 0;
    process->signal_frame_depth = 0;
    for (size_t i = 0; i < SIGNAL_COUNT; ++i) {
        if (process->signal_actions[i].handler == 1)
            continue;
        process->signal_actions[i].handler = 0;
        process->signal_actions[i].flags = 0;
        process->signal_actions[i].restorer = 0;
        process->signal_actions[i].mask = 0;
    }
    reload_page_table();
}

uint64_t process_brk(uint64_t requested)
{
    struct process *process = current_process();
    if (!process_initialized)
        return 0;
    if (requested == 0)
        return process->program_break;
    if (requested < process->heap_base ||
        requested >= USER_END - USER_STACK_RESERVE)
        return process->program_break;

    if (requested > process->program_break) {
        size_t first_page =
            (size_t)((process->program_break - USER_BASE) / PAGE_SIZE);
        size_t page_limit =
            (size_t)((requested - USER_BASE + PAGE_SIZE - 1) / PAGE_SIZE);
        for (size_t page = first_page; page < page_limit; ++page) {
            if (mmap_page_in_use(page))
                return process->program_break;
        }

        for (uint64_t address = process->program_break;
             address < requested; ++address)
            process->user_memory[address - USER_BASE] = 0;
        for (size_t page = first_page; page < page_limit; ++page)
            set_user_page_permissions(process, page, 3);
        reload_page_table();
    }

    process->program_break = requested;
    return process->program_break;
}

long process_mmap(uint64_t address, uint64_t length, uint64_t protection,
                  uint64_t flags)
{
    struct process *process = current_process();
    const uint64_t map_private = 0x02;
    const uint64_t map_anonymous = 0x20;
    const uint64_t map_noreserve = 0x4000;
    const uint64_t map_stack = 0x20000;
    const uint64_t supported_flags =
        map_private | map_anonymous | map_noreserve | map_stack;
    (void)address;

    if (!process_initialized || length == 0 || protection > 7 ||
        (flags & (map_private | map_anonymous)) !=
            (map_private | map_anonymous) ||
        (flags & ~supported_flags) != 0)
        return -22;
    if (length > USER_SIZE - (PAGE_SIZE - 1))
        return -12;

    uint64_t rounded_length =
        (length + PAGE_SIZE - 1) & ~((uint64_t)PAGE_SIZE - 1);
    size_t pages = (size_t)(rounded_length / PAGE_SIZE);
    size_t lower_page = (size_t)(
        (process->program_break - USER_BASE + PAGE_SIZE - 1) / PAGE_SIZE);
    size_t page_limit =
        USER_PAGE_COUNT - USER_STACK_RESERVE / PAGE_SIZE;
    if (pages > page_limit || lower_page > page_limit - pages)
        return -12;

    size_t search_end = page_limit;
    size_t start_page = USER_PAGE_COUNT;
    while (search_end >= lower_page + pages) {
        size_t candidate = search_end - pages;
        bool available = true;
        for (size_t page = candidate; page < search_end; ++page) {
            if (mmap_page_in_use(page)) {
                available = false;
                break;
            }
        }
        if (available) {
            start_page = candidate;
            break;
        }
        --search_end;
    }
    if (start_page == USER_PAGE_COUNT)
        return -12;

    for (size_t page = start_page; page < start_page + pages; ++page) {
        set_mmap_page(page, true);
        set_user_page_permissions(process, page, protection);
        for (size_t byte = 0; byte < PAGE_SIZE; ++byte)
            process->user_memory[page * PAGE_SIZE + byte] = 0;
    }
    reload_page_table();
    return (long)(USER_BASE + start_page * PAGE_SIZE);
}

long process_munmap(uint64_t address, uint64_t length)
{
    struct process *process = current_process();
    if (!process_initialized || length == 0 ||
        (address & (PAGE_SIZE - 1)) != 0 ||
        address < USER_BASE || address >= USER_END ||
        length > USER_SIZE - (PAGE_SIZE - 1))
        return -22;

    uint64_t rounded_length =
        (length + PAGE_SIZE - 1) & ~((uint64_t)PAGE_SIZE - 1);
    if (rounded_length > USER_END - address)
        return -22;
    size_t first_page = (size_t)((address - USER_BASE) / PAGE_SIZE);
    size_t pages = (size_t)(rounded_length / PAGE_SIZE);
    for (size_t page = first_page; page < first_page + pages; ++page) {
        if (!mmap_page_in_use(page))
            return -22;
    }

    for (size_t page = first_page; page < first_page + pages; ++page) {
        set_mmap_page(page, false);
        process->page_tables[page / PAGE_TABLE_ENTRIES]
                            [page % PAGE_TABLE_ENTRIES] = 0;
    }
    reload_page_table();
    return 0;
}

long process_mprotect(uint64_t address, uint64_t length,
                      uint64_t protection)
{
    struct process *process = current_process();
    if (!process_initialized || length == 0 || protection > 7 ||
        (address & (PAGE_SIZE - 1)) != 0 ||
        address < USER_BASE || address >= USER_END ||
        length > USER_SIZE - (PAGE_SIZE - 1))
        return -22;

    uint64_t rounded_length =
        (length + PAGE_SIZE - 1) & ~((uint64_t)PAGE_SIZE - 1);
    if (rounded_length > USER_END - address)
        return -22;
    size_t first_page = (size_t)((address - USER_BASE) / PAGE_SIZE);
    size_t pages = (size_t)(rounded_length / PAGE_SIZE);
    size_t heap_pages =
        (size_t)((process->program_break - USER_BASE + PAGE_SIZE - 1) /
                 PAGE_SIZE);
    for (size_t page = first_page; page < first_page + pages; ++page) {
        bool in_heap = page < heap_pages;
        if (!in_heap && !mmap_page_in_use(page) &&
            (process->page_tables[page / PAGE_TABLE_ENTRIES]
                                 [page % PAGE_TABLE_ENTRIES] &
             PAGE_PRESENT) == 0)
            return -12;
    }

    for (size_t page = first_page; page < first_page + pages; ++page)
        set_user_page_permissions(process, page, protection);
    reload_page_table();
    return 0;
}

long process_fork(struct syscall_frame *frame)
{
    struct process *parent = current_process();
    if (!process_initialized || frame == 0)
        return -11;

    unsigned int child_index = PROCESS_COUNT;
    for (unsigned int i = 1; i < PROCESS_COUNT; ++i) {
        if (!processes[i].used) {
            child_index = i;
            break;
        }
    }
    if (child_index == PROCESS_COUNT)
        return -11;

    struct process *child = &processes[child_index];
    child->used = true;
    child->runnable = true;
    child->exited = false;
    set_process_name(child, parent->name);
    child->pid = next_process_id++;
    child->parent_pid = parent->pid;
    child->process_group = parent->process_group;
    child->session_id = parent->session_id;
    child->fs_base = parent->fs_base;
    child->clear_child_tid = 0;
    child->exit_status = 0;
    child->user_rsp = syscall_user_rsp;
    child->wait_pid = 0;
    child->wait_status_address = 0;
    child->wait_rusage_address = 0;
    child->wait_options = 0;
    child->waiting = false;
    child->stopped = false;
    child->continued = false;
    child->execed = false;
    child->stop_reported = false;
    child->stop_signal = 0;
    child->pending_signals = 0;
    child->blocked_signals = parent->blocked_signals;
    child->signal_frame_depth = 0;
    child->termination_signal = 0;
    for (size_t i = 0; i < SIGNAL_COUNT; ++i)
        child->signal_actions[i] = parent->signal_actions[i];
    for (size_t i = 0; i < SIGNAL_COUNT; ++i) {
        child->signal_senders[i] = 0;
        child->signal_codes[i] = 0;
        child->signal_statuses[i] = 0;
    }
    child->heap_base = parent->heap_base;
    child->program_break = parent->program_break;
    child->saved_frame = *frame;
    child->saved_frame.rax = 0;

    for (size_t i = 0; i < USER_SIZE; ++i)
        child->user_memory[i] = parent->user_memory[i];
    for (size_t i = 0; i < sizeof(child->mmap_page_bitmap); ++i)
        child->mmap_page_bitmap[i] = parent->mmap_page_bitmap[i];

    initialize_page_tables(child);
    for (size_t page = 0; page < USER_PAGE_COUNT; ++page) {
        size_t table = page / PAGE_TABLE_ENTRIES;
        size_t entry = page % PAGE_TABLE_ENTRIES;
        uint64_t parent_entry = parent->page_tables[table][entry];
        uint64_t permissions = parent_entry & 0xFFFu;
        uint64_t physical =
            (uint64_t)(uintptr_t)(child->user_memory + page * PAGE_SIZE);
        child->page_tables[table][entry] =
            parent_entry == 0 ? 0 : physical | permissions;
    }

    return (long)child->pid;
}

static void write_wait_result(struct process *parent, struct process *child,
                              uint64_t status_address,
                              uint64_t rusage_address)
{
    if (status_address != 0) {
        uint32_t status;
        if (child->termination_signal != 0)
            status = (uint32_t)child->termination_signal;
        else if (!child->exited && child->stopped)
            status = ((uint32_t)child->stop_signal << 8) |
                     WAIT_STOPPED_STATUS;
        else if (!child->exited && child->continued)
            status = WAIT_CONTINUED_STATUS;
        else
            status = (uint32_t)(child->exit_status & 0xFFu) << 8;
        unsigned char *destination =
            parent->user_memory + (status_address - USER_BASE);
        for (size_t i = 0; i < sizeof(status); ++i)
            destination[i] = (unsigned char)(status >> (i * 8));
    }

    if (rusage_address != 0) {
        unsigned char *destination =
            parent->user_memory + (rusage_address - USER_BASE);
        for (size_t i = 0; i < 144; ++i)
            destination[i] = 0;
    }
}

static bool wait_pid_matches_child(const struct process *parent,
                                   const struct process *child,
                                   int64_t requested_pid)
{
    if (requested_pid == -1)
        return true;
    if (requested_pid == 0)
        return child->process_group == parent->process_group;
    if (requested_pid < -1)
        return child->process_group == (uint64_t)-requested_pid;
    return child->pid == (uint64_t)requested_pid;
}

long process_wait4(int64_t requested_pid, uint64_t status_address,
                   uint64_t options, uint64_t rusage_address)
{
    struct process *parent = current_process();
    if (requested_pid == INT64_MIN ||
        (options & ~(WAIT_NOHANG | WAIT_UNTRACED | WAIT_CONTINUED)) != 0)
        return -22;

    bool has_matching_child = false;
    for (unsigned int i = 0; i < PROCESS_COUNT; ++i) {
        struct process *child = &processes[i];
        if (!child->used || child->parent_pid != parent->pid ||
            !wait_pid_matches_child(parent, child, requested_pid))
            continue;

        has_matching_child = true;
        if (child->exited) {
            uint64_t child_pid = child->pid;
            write_wait_result(parent, child, status_address,
                              rusage_address);
            child->used = false;
            return (long)child_pid;
        }
        if (child->stopped && (options & WAIT_UNTRACED) != 0 &&
            !child->stop_reported) {
            write_wait_result(parent, child, status_address,
                              rusage_address);
            child->stop_reported = true;
            return (long)child->pid;
        }
        if (child->continued && (options & WAIT_CONTINUED) != 0) {
            write_wait_result(parent, child, status_address,
                              rusage_address);
            child->continued = false;
            return (long)child->pid;
        }
    }

    if (!has_matching_child)
        return -10;
    if ((options & WAIT_NOHANG) != 0)
        return 0;
    return SYSCALL_WAIT_SENTINEL;
}

static int find_runnable_process(void)
{
    for (unsigned int step = 1; step <= PROCESS_COUNT; ++step) {
        unsigned int index =
            (current_process_index + step) % PROCESS_COUNT;
        if (processes[index].used && processes[index].runnable)
            return (int)index;
    }
    return -1;
}

static bool signal_number_valid(int signal)
{
    return signal > 0 && signal <= SIGNAL_COUNT &&
           (signal < 32 || signal > 33);
}

static uint64_t signal_bit(int signal)
{
    return 1ULL << (signal - 1);
}

static bool signal_default_ignored(int signal)
{
    return signal == SIGNAL_SIGCHLD || signal == SIGNAL_SIGCONT ||
           signal == 23 || signal == 28;
}

static bool signal_ignored(const struct process *process, int signal)
{
    uint64_t handler = process->signal_actions[signal - 1].handler;
    return handler == 1 ||
           (handler == 0 && signal_default_ignored(signal));
}

int process_signal_action(int signal,
                          const struct process_signal_action *action,
                          struct process_signal_action *old_action)
{
    const uint64_t supported_flags =
        SIGNAL_SA_NOCLDSTOP | SIGNAL_SA_RESTORER | SIGNAL_SA_RESTART |
        SIGNAL_SA_NODEFER | SIGNAL_SA_RESETHAND | SIGNAL_SA_SIGINFO;
    if (!signal_number_valid(signal) || signal == SIGNAL_SIGKILL ||
        signal == SIGNAL_SIGSTOP ||
        (action != 0 &&
         (action->handler > 1 &&
          (action->handler < USER_BASE || action->handler >= USER_END))) ||
        (action != 0 && (action->flags & ~supported_flags) != 0) ||
        (action != 0 && (action->flags & SIGNAL_SA_RESTORER) != 0 &&
         (action->restorer < USER_BASE || action->restorer >= USER_END)))
        return -22;

    struct process *process = current_process();
    struct process_signal_action *current =
        &process->signal_actions[signal - 1];
    if (old_action != 0)
        *old_action = *current;
    if (action != 0) {
        *current = *action;
        if (action->handler == 1)
            process->pending_signals &= ~signal_bit(signal);
    }
    return 0;
}

uint64_t process_signal_pending(void)
{
    struct process *process = current_process();
    return process->pending_signals & process->blocked_signals;
}

long process_signal_mask(int how, uint64_t set, uint64_t *old_set)
{
    struct process *process = current_process();
    if (old_set != 0)
        *old_set = process->blocked_signals;
    if (how < 0)
        return 0;
    if (how > 2)
        return -22;

    set &= ~signal_bit(SIGNAL_SIGKILL);
    set &= ~signal_bit(SIGNAL_SIGSTOP);
    if (how == 0)
        process->blocked_signals |= set;
    else if (how == 1)
        process->blocked_signals &= ~set;
    else
        process->blocked_signals = set;
    return 0;
}

static bool signal_is_stop(int signal)
{
    return signal == SIGNAL_SIGSTOP || signal == SIGNAL_SIGTSTP ||
           signal == SIGNAL_SIGTTIN || signal == SIGNAL_SIGTTOU;
}

static void queue_process_signal(struct process *target, int signal,
                                 uint64_t sender_pid, int code,
                                 int status)
{
    uint64_t bit = signal_bit(signal);
    if (signal == SIGNAL_SIGCONT) {
        target->pending_signals &=
            ~(signal_bit(SIGNAL_SIGSTOP) | signal_bit(SIGNAL_SIGTSTP) |
              signal_bit(SIGNAL_SIGTTIN) | signal_bit(SIGNAL_SIGTTOU));
        if (target->stopped) {
            target->stopped = false;
            target->stop_signal = 0;
            target->stop_reported = false;
            target->continued = true;
            target->runnable = true;
            notify_parent_job_event(target, CLD_CONTINUED);
        }
    } else if (signal_is_stop(signal)) {
        target->pending_signals &= ~signal_bit(SIGNAL_SIGCONT);
    }

    if (signal_ignored(target, signal) &&
        signal != SIGNAL_SIGKILL && signal != SIGNAL_SIGSTOP)
        return;

    if (signal != SIGNAL_SIGCONT ||
        target->signal_actions[signal - 1].handler != 0)
        target->pending_signals |= bit;
    target->signal_senders[signal - 1] = sender_pid;
    target->signal_codes[signal - 1] = code;
    target->signal_statuses[signal - 1] = status;
    if (target->stopped &&
        (signal == SIGNAL_SIGKILL || signal == SIGNAL_SIGCONT)) {
        target->stopped = false;
        target->runnable = true;
    }
    if (target->waiting && (target->blocked_signals & bit) == 0) {
        target->waiting = false;
        target->wait_options = 0;
        target->runnable = true;
        target->saved_frame.rax = (uint64_t)-4;
    }
}

long process_signal_group(uint64_t process_group, int signal)
{
    if (process_group == 0 || signal < 0 || signal > SIGNAL_COUNT ||
        (signal != 0 && !signal_number_valid(signal)))
        return -22;

    uint64_t sender_pid = current_process()->pid;
    bool found = false;
    for (unsigned int i = 0; i < PROCESS_COUNT; ++i) {
        struct process *target = &processes[i];
        if (!target->used || target->exited ||
            target->process_group != process_group)
            continue;
        found = true;
        if (signal != 0)
            queue_process_signal(target, signal, sender_pid, SI_USER, 0);
    }
    return found ? 0 : -3;
}

long process_kill(int64_t pid, int signal)
{
    if (signal < 0 || signal > SIGNAL_COUNT ||
        (signal != 0 && !signal_number_valid(signal)))
        return -22;
    if (pid == INT64_MIN)
        return -3;

    struct process *sender = current_process();
    if (pid == 0)
        return process_signal_group(sender->process_group, signal);
    if (pid < -1)
        return process_signal_group((uint64_t)-pid, signal);

    bool found = false;
    for (unsigned int i = 0; i < PROCESS_COUNT; ++i) {
        struct process *target = &processes[i];
        if (!target->used || target->exited)
            continue;
        bool matches = pid > 0
                           ? target->pid == (uint64_t)pid
                           : target != sender && target->pid != 1;
        if (!matches)
            continue;
        found = true;
        if (signal != 0)
            queue_process_signal(target, signal, sender->pid, SI_USER, 0);
    }
    if (!found)
        return -3;
    return 0;
}

static int deliver_pending_signal(struct process *process,
                                  struct syscall_frame *frame,
                                  uint64_t *user_rsp)
{
    for (int signal = 1; signal <= SIGNAL_COUNT; ++signal) {
        uint64_t bit = signal_bit(signal);
        if ((process->pending_signals & bit) == 0 ||
            (process->blocked_signals & bit) != 0)
            continue;

        process->pending_signals &= ~bit;
        struct process_signal_action *action =
            &process->signal_actions[signal - 1];
        if (action->handler == 1 ||
            (action->handler == 0 && signal_default_ignored(signal)))
            continue;

        if (action->handler == 0 && signal_is_stop(signal)) {
            process->stopped = true;
            process->runnable = false;
            process->stop_signal = signal;
            process->stop_reported = false;
            process->saved_frame = *frame;
            process->saved_frame.rax = (uint64_t)-4;
            process->user_rsp = *user_rsp;
            notify_parent_job_event(process, CLD_STOPPED);
            return -2;
        }
        if (action->handler == 0 || process->signal_frame_depth >= 8)
            return signal;
        uint64_t handler = action->handler;
        uint64_t action_flags = action->flags;
        uint64_t action_restorer = action->restorer;
        uint64_t action_mask = action->mask;

        uint64_t current_rsp = *user_rsp;
        size_t frame_size = sizeof(struct linux_rt_signal_frame);
        if (current_rsp < USER_BASE + frame_size + 16 ||
            current_rsp > USER_END)
            return 11;
        uint64_t frame_address =
            (current_rsp - frame_size - 16) & ~15ULL;
        frame_address -= 8;
        if (frame_address < USER_BASE ||
            frame_size + 9 > USER_END - frame_address ||
            frame_address < process->program_break)
            return 11;

        struct linux_rt_signal_frame signal_frame = {0};
        if ((action_flags & SIGNAL_SA_RESTORER) != 0) {
            signal_frame.restorer = action_restorer;
        } else {
            signal_frame.restorer = frame_address + frame_size;
            static const unsigned char restorer_code[] = {
                0xB8, 15, 0, 0, 0, 0x0F, 0x05, 0x0F, 0x0B
            };
            for (size_t i = 0; i < sizeof(restorer_code); ++i)
                process->user_memory[signal_frame.restorer - USER_BASE + i] =
                    restorer_code[i];
        }

        uint64_t *registers =
            signal_frame.context.machine_context.registers;
        registers[0] = frame->r8;
        registers[1] = frame->r9;
        registers[2] = frame->r10;
        registers[3] = frame->r11;
        registers[4] = frame->r12;
        registers[5] = frame->r13;
        registers[6] = frame->r14;
        registers[7] = frame->r15;
        registers[8] = frame->rdi;
        registers[9] = frame->rsi;
        registers[10] = frame->rbp;
        registers[11] = frame->rbx;
        registers[12] = frame->rdx;
        registers[13] = frame->rax;
        registers[14] = frame->rcx;
        registers[15] = current_rsp;
        registers[16] = frame->rcx;
        registers[17] = frame->r11;
        registers[18] = 0x23;
        registers[21] = process->blocked_signals;
        signal_frame.context.machine_context.fpregs =
            USER_BASE + frame_address - USER_BASE +
            offsetof(struct linux_rt_signal_frame, context) +
            offsetof(struct linux_ucontext, fpstate);
        signal_frame.context.signal_mask[0] = process->blocked_signals;
        signal_frame.info.signal = signal;
        signal_frame.info.code = process->signal_codes[signal - 1];
        signal_frame.info.data.child.pid =
            (int32_t)process->signal_senders[signal - 1];
        signal_frame.info.data.child.status =
            process->signal_statuses[signal - 1];

        unsigned char *destination =
            process->user_memory + (frame_address - USER_BASE);
        const unsigned char *source =
            (const unsigned char *)&signal_frame;
        for (size_t i = 0; i < sizeof(signal_frame); ++i)
            destination[i] = source[i];
        *(uint64_t *)(void *)destination = signal_frame.restorer;

        process->blocked_signals |= action_mask;
        if ((action_flags & SIGNAL_SA_NODEFER) == 0)
            process->blocked_signals |= bit;
        process->blocked_signals &= ~signal_bit(SIGNAL_SIGKILL);
        process->blocked_signals &= ~signal_bit(SIGNAL_SIGSTOP);
        ++process->signal_frame_depth;
        if ((action_flags & SIGNAL_SA_RESETHAND) != 0) {
            action->handler = 0;
            action->flags = 0;
            action->restorer = 0;
            action->mask = 0;
        }
        frame->rax = 0;
        frame->rdi = (uint64_t)signal;
        frame->rsi = (action_flags & SIGNAL_SA_SIGINFO) != 0
                         ? USER_BASE + frame_address - USER_BASE +
                               offsetof(struct linux_rt_signal_frame, info)
                         : 0;
        frame->rdx = (action_flags & SIGNAL_SA_SIGINFO) != 0
                         ? USER_BASE + frame_address - USER_BASE +
                               offsetof(struct linux_rt_signal_frame, context)
                         : 0;
        frame->rcx = handler;
        frame->r11 = 0x2;
        *user_rsp = frame_address;
        return -1;
    }
    return 0;
}

static long restore_signal_frame(struct process *process,
                                 struct syscall_frame *frame)
{
    if (process->signal_frame_depth == 0 || syscall_user_rsp < USER_BASE + 8)
        return -14;
    uint64_t frame_address = syscall_user_rsp - 8;
    if (frame_address < USER_BASE ||
        sizeof(struct linux_rt_signal_frame) > USER_END - frame_address)
        return -14;

    const struct linux_rt_signal_frame *saved =
        (const struct linux_rt_signal_frame *)(const void *)(
            process->user_memory + (frame_address - USER_BASE));
    const struct linux_mcontext *context = &saved->context.machine_context;
    const uint64_t *registers = context->registers;
    if (registers[15] < USER_BASE || registers[15] > USER_END ||
        registers[16] < USER_BASE || registers[16] >= USER_END)
        return -14;

    frame->r8 = registers[0];
    frame->r9 = registers[1];
    frame->r10 = registers[2];
    frame->r11 = (registers[17] & ~0x200ULL) | 0x2ULL;
    frame->r12 = registers[4];
    frame->r13 = registers[5];
    frame->r14 = registers[6];
    frame->r15 = registers[7];
    frame->rdi = registers[8];
    frame->rsi = registers[9];
    frame->rbp = registers[10];
    frame->rbx = registers[11];
    frame->rdx = registers[12];
    frame->rax = registers[13];
    frame->rcx = registers[16];
    syscall_user_rsp = registers[15];
    process->blocked_signals = saved->context.signal_mask[0];
    process->blocked_signals &= ~signal_bit(SIGNAL_SIGKILL);
    process->blocked_signals &= ~signal_bit(SIGNAL_SIGSTOP);
    --process->signal_frame_depth;
    return 0;
}

static bool wait_matches_child(const struct process *parent,
                               const struct process *child)
{
    return parent->waiting && parent->pid == child->parent_pid &&
           wait_pid_matches_child(parent, child, parent->wait_pid);
}

static void notify_parent_job_event(struct process *child, int code)
{
    struct process *parent = find_process_by_pid(child->parent_pid);
    if (parent == 0 || parent->exited)
        return;

    struct process_signal_action *action =
        &parent->signal_actions[SIGNAL_SIGCHLD - 1];
    bool stop_event = code == CLD_STOPPED || code == CLD_CONTINUED;
    if (!(stop_event &&
          (action->flags & SIGNAL_SA_NOCLDSTOP) != 0))
        queue_process_signal(parent, SIGNAL_SIGCHLD, child->pid, code,
                             child->stop_signal);

    bool requested_event =
        (code == CLD_STOPPED &&
         (parent->wait_options & WAIT_UNTRACED) != 0) ||
        (code == CLD_CONTINUED &&
         (parent->wait_options & WAIT_CONTINUED) != 0);
    if (!requested_event || !wait_matches_child(parent, child))
        return;

    write_wait_result(parent, child, parent->wait_status_address,
                      parent->wait_rusage_address);
    if (code == CLD_STOPPED)
        child->stop_reported = true;
    else
        child->continued = false;
    parent->saved_frame.rax = child->pid;
    parent->waiting = false;
    parent->wait_options = 0;
    parent->runnable = true;
}

static void finish_child_exit(struct process *child)
{
    bool parent_exists = false;
    for (unsigned int i = 0; i < PROCESS_COUNT; ++i) {
        struct process *parent = &processes[i];
        if (!parent->used || parent->pid != child->parent_pid ||
            parent->exited)
            continue;

        parent_exists = true;
        queue_process_signal(parent, SIGNAL_SIGCHLD, child->pid,
                             child->termination_signal != 0 ? CLD_KILLED
                                                            : CLD_EXITED,
                             child->termination_signal != 0
                                 ? child->termination_signal
                                 : (int)child->exit_status);
        if (!wait_matches_child(parent, child))
            continue;

        write_wait_result(parent, child, parent->wait_status_address,
                          parent->wait_rusage_address);
        parent->saved_frame.rax = child->pid;
        parent->waiting = false;
        parent->wait_options = 0;
        parent->runnable = true;
        child->used = false;
        return;
    }
    if (!parent_exists)
        child->used = false;
}

static void clear_tid_on_exit(struct process *process)
{
    uint64_t address = process->clear_child_tid;
    process->clear_child_tid = 0;
    if (address == 0)
        return;

    size_t offset = (size_t)(address - USER_BASE);
    for (size_t i = 0; i < sizeof(uint32_t); ++i)
        process->user_memory[offset + i] = 0;
}

long process_schedule(struct syscall_frame *frame, long syscall_result)
{
    struct process *process = current_process();
    bool terminated_by_signal = false;
    bool stopped_by_signal = false;

    if (syscall_result == SYSCALL_SIGRETURN_SENTINEL) {
        long result = restore_signal_frame(process, frame);
        if (result != 0) {
            frame->rax = (uint64_t)result;
            syscall_result = result;
        } else {
            syscall_result = (long)frame->rax;
        }
    }

    if (syscall_result == SYSCALL_WAIT_SENTINEL) {
        frame->rax = (uint64_t)-4;
        int signal = deliver_pending_signal(process, frame,
                                            &syscall_user_rsp);
        if (signal < 0)
            syscall_result = -4;
        else if (signal > 0) {
            process->termination_signal = signal;
            process->runnable = false;
            clear_tid_on_exit(process);
            process->exited = true;
            process->waiting = false;
            terminated_by_signal = true;
            if (current_process_index != 0)
                finish_child_exit(process);
        } else if (signal == -2) {
            stopped_by_signal = true;
        }
    } else if (syscall_result != SYSCALL_EXIT_SENTINEL) {
        frame->rax = (uint64_t)syscall_result;
    }

    if (syscall_result != SYSCALL_EXIT_SENTINEL &&
        syscall_result != SYSCALL_WAIT_SENTINEL) {
        int signal = deliver_pending_signal(process, frame,
                                            &syscall_user_rsp);
        if (signal > 0) {
            process->termination_signal = signal;
            process->runnable = false;
            clear_tid_on_exit(process);
            process->exited = true;
            process->waiting = false;
            terminated_by_signal = true;
            if (current_process_index != 0)
                finish_child_exit(process);
        } else if (signal == -2) {
            stopped_by_signal = true;
        }
    }

    if (terminated_by_signal) {
        if (current_process_index == 0)
            process_exit_status = (uint64_t)(128 + process->termination_signal);
    } else if (stopped_by_signal) {
        process->saved_frame = *frame;
        process->saved_frame.rax = (uint64_t)syscall_result;
        process->user_rsp = syscall_user_rsp;
    } else if (syscall_result == SYSCALL_EXIT_SENTINEL) {
        process->exit_status = frame->rdi;
        process->termination_signal = 0;
        process->runnable = false;
        clear_tid_on_exit(process);
        process->exited = true;
        if (current_process_index != 0)
            finish_child_exit(process);
    } else if (syscall_result == SYSCALL_WAIT_SENTINEL) {
        process->saved_frame = *frame;
        process->saved_frame.rax = 0;
        process->user_rsp = syscall_user_rsp;
        process->wait_pid = (int64_t)frame->rdi;
        process->wait_status_address = frame->rsi;
        process->wait_rusage_address = frame->r10;
        process->wait_options = frame->rdx;
        process->waiting = true;
        process->runnable = false;
    } else {
        process->saved_frame = *frame;
        process->saved_frame.rax = (uint64_t)syscall_result;
        process->user_rsp = syscall_user_rsp;
    }

    int next_index = find_runnable_process();
    while (next_index >= 0) {
        struct process *next = &processes[next_index];
        int signal = deliver_pending_signal(next, &next->saved_frame,
                                            &next->user_rsp);
        if (signal == -2) {
            next_index = find_runnable_process();
            continue;
        }
        if (signal <= 0)
            break;
        next->termination_signal = signal;
        next->runnable = false;
        clear_tid_on_exit(next);
        next->exited = true;
        next->waiting = false;
        if (next_index != 0)
            finish_child_exit(next);
        else
            process_exit_status = (uint64_t)(128 + signal);
        next_index = find_runnable_process();
    }
    if (next_index < 0) {
        if (syscall_result == SYSCALL_WAIT_SENTINEL) {
            process->waiting = false;
            process->runnable = true;
            process->saved_frame.rax = (uint64_t)-10;
            frame->rax = (uint64_t)-10;
            return -10;
        }
        process_exit_status = processes[0].exit_status;
        return SYSCALL_EXIT_SENTINEL;
    }

    if ((unsigned int)next_index == current_process_index) {
        if (syscall_result == SYSCALL_EXIT_SENTINEL) {
            process_exit_status = processes[0].exit_status;
            return SYSCALL_EXIT_SENTINEL;
        }
        if (syscall_result == SYSCALL_WAIT_SENTINEL) {
            process->waiting = false;
            process->runnable = true;
            process->saved_frame.rax = (uint64_t)-10;
            frame->rax = (uint64_t)-10;
            return -10;
        }
        return syscall_result;
    }

    current_process_index = (unsigned int)next_index;
    struct process *next = current_process();
    activate_process(next);
    *frame = next->saved_frame;
    syscall_user_rsp = next->user_rsp;
    return SYSCALL_SWITCH_SENTINEL;
}

uint64_t process_getpid(void)
{
    return current_process()->pid;
}

uint64_t process_gettid(void)
{
    return current_process()->pid;
}

long process_set_tid_address(uint64_t address)
{
    if (address != 0 &&
        (address < USER_BASE || address > USER_END - sizeof(uint32_t)))
        return -14;
    current_process()->clear_child_tid = address;
    return (long)process_gettid();
}

uint64_t process_getppid(void)
{
    return current_process()->parent_pid;
}

uint64_t process_getpgrp(void)
{
    return current_process()->process_group;
}

long process_arch_prctl(int code, uint64_t address)
{
    struct process *process = current_process();
    if (code == ARCH_SET_FS) {
        if (address != 0 &&
            (address < USER_BASE || address >= USER_END))
            return -22;
        process->fs_base = address;
        uint32_t low = (uint32_t)address;
        uint32_t high = (uint32_t)(address >> 32);
        __asm__ volatile ("wrmsr"
                          :
                          : "c"(IA32_FS_BASE), "a"(low), "d"(high));
        return 0;
    }

    if (code == ARCH_GET_FS) {
        if (address < USER_BASE || address > USER_END - sizeof(uint64_t))
            return -14;
        *(uint64_t *)(uintptr_t)address = process->fs_base;
        return 0;
    }

    return -22;
}

static struct process *find_process_by_pid(uint64_t pid)
{
    for (unsigned int i = 0; i < PROCESS_COUNT; ++i) {
        if (processes[i].used && processes[i].pid == pid)
            return &processes[i];
    }
    return 0;
}

static bool process_group_exists(uint64_t process_group, uint64_t session_id)
{
    for (unsigned int i = 0; i < PROCESS_COUNT; ++i) {
        if (processes[i].used &&
            processes[i].process_group == process_group &&
            processes[i].session_id == session_id)
            return true;
    }
    return false;
}

long process_getpgid(int64_t pid)
{
    struct process *target =
        pid == 0 ? current_process()
                 : (pid > 0 ? find_process_by_pid((uint64_t)pid) : 0);
    if (target == 0)
        return -3;
    return (long)target->process_group;
}

long process_setpgid(int64_t pid, int64_t process_group)
{
    struct process *caller = current_process();
    struct process *target =
        pid == 0 ? caller
                 : (pid > 0 ? find_process_by_pid((uint64_t)pid) : 0);
    if (target == 0)
        return -3;
    if (process_group < 0)
        return -22;
    if (target != caller &&
        (target->parent_pid != caller->pid || target->execed))
        return target->parent_pid == caller->pid ? -13 : -1;
    if (target->session_id != caller->session_id ||
        target->session_id == target->pid)
        return -1;

    uint64_t new_group =
        process_group == 0 ? target->pid : (uint64_t)process_group;
    if (new_group != target->pid &&
        !process_group_exists(new_group, target->session_id))
        return -3;
    target->process_group = new_group;
    return 0;
}

long process_setsid(void)
{
    struct process *process = current_process();
    if (process->process_group == process->pid ||
        process_group_exists(process->pid, process->session_id))
        return -1;
    process->session_id = process->pid;
    process->process_group = process->pid;
    return (long)process->session_id;
}

long process_getsid(int64_t pid)
{
    struct process *target =
        pid == 0 ? current_process()
                 : (pid > 0 ? find_process_by_pid((uint64_t)pid) : 0);
    return target == 0 ? -3 : (long)target->session_id;
}

uint64_t process_tty_foreground_pgrp(void)
{
    return tty_foreground_process_group;
}

long process_tty_set_foreground_pgrp(uint64_t process_group)
{
    struct process *caller = current_process();
    if (!process_group_exists(process_group, caller->session_id))
        return -3;
    tty_foreground_process_group = process_group;
    return 0;
}

static long prepare_exec_image(const char *path,
                               const struct exec_arguments *arguments,
                               struct loaded_elf *image,
                               uint64_t *stack_pointer)
{
    int fd = vfs_open(path, VFS_OPEN_READ);
    if (fd < 0)
        return -2;

    size_t file_size;
    if (vfs_get_size(fd, &file_size) != 0) {
        vfs_close(fd);
        return -5;
    }

    int load_result =
        load_elf(fd, file_size, image, exec_staging_memory);
    int close_result = vfs_close(fd);
    if (load_result != 0)
        return -8;
    if (close_result != 0)
        return -5;
    if (build_initial_stack(path, image, arguments, exec_staging_memory,
                            stack_pointer) != 0)
        return -7;
    return 0;
}

long process_execve(const char *path, uint64_t argv_address,
                    uint64_t envp_address, struct syscall_frame *frame)
{
    if (!process_initialized || path == 0 || frame == 0)
        return -22;

    struct process *process = current_process();
    long result = collect_exec_arguments(process, argv_address,
                                         envp_address);
    if (result != 0)
        return result;

    struct loaded_elf image;
    uint64_t stack;
    result = prepare_exec_image(path, &pending_exec_arguments, &image,
                                &stack);
    if (result != 0)
        return result;

    install_exec_image(process, &image);
    set_process_name(process, path);
    syscall_user_rsp = stack;
    frame->r15 = 0;
    frame->r14 = 0;
    frame->r13 = 0;
    frame->r12 = 0;
    frame->rbp = 0;
    frame->rbx = 0;
    frame->r9 = 0;
    frame->r8 = 0;
    frame->r10 = 0;
    frame->rdx = 0;
    frame->rsi = 0;
    frame->rdi = 0;
    frame->rax = 0;
    frame->rcx = image.entry;
    frame->r11 = 0x2;
    return 0;
}

long process_exec(const char *path)
{
    if (!process_initialized) {
        bootitinit_fail("Process subsystem is not initialized");
        return -1;
    }

    reset_exec_arguments();
    uint32_t path_offset;
    long result = append_exec_argument(&pending_exec_arguments, path,
                                       VFS_PATH_MAX, &path_offset);
    if (result != 0) {
        bootitinit_fail("Could not prepare init arguments");
        return -1;
    }
    pending_exec_arguments.argv_offsets[0] = path_offset;
    pending_exec_arguments.argc = 1;
    struct loaded_elf image;
    uint64_t stack;
    result = prepare_exec_image(path, &pending_exec_arguments, &image,
                                &stack);
    if (result != 0) {
        bootitinit_fail("Could not prepare initial ELF image");
        return -1;
    }

    install_exec_image(current_process(), &image);
    set_process_name(current_process(), path);
    process_exit_status = 0;
    bootitinit_info("ELF loaded; entering ring 3");
    return user_enter(image.entry, stack);
}
