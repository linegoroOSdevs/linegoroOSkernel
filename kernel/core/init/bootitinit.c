
//the init system for the kernel, this is the first code that runs after the bootloader
#include "bootitinit.h"

#define VGA_WIDTH 80
#define VGA_HEIGHT 25
#define VGA_CELLS (VGA_WIDTH * VGA_HEIGHT)

static volatile unsigned short *const vga =
    (volatile unsigned short *)0xB8000;
static unsigned int cursor;

static void scroll_if_needed(void)
{
    if (cursor < VGA_CELLS)
        return;

    for (unsigned int i = 0; i < VGA_WIDTH * (VGA_HEIGHT - 1); ++i)
        vga[i] = vga[i + VGA_WIDTH];

    for (unsigned int i = VGA_WIDTH * (VGA_HEIGHT - 1); i < VGA_CELLS; ++i)
        vga[i] = 0x0F20;

    cursor = VGA_WIDTH * (VGA_HEIGHT - 1);
}

static void put_char(char character, unsigned char color)
{
    __asm__ volatile ("outb %0, $0xE9" : : "a"(character));

    if (character == '\r')
        return;

    if (character == '\b') {
        if (cursor > 0) {
            --cursor;
            vga[cursor] = 0x0F20;
        }
        return;
    }

    if (character == '\n') {
        cursor = ((cursor / VGA_WIDTH) + 1) * VGA_WIDTH;
        scroll_if_needed();
        return;
    }

    vga[cursor++] = (unsigned short)(((unsigned short)color << 8) |
                                     (unsigned char)character);
    scroll_if_needed();
}

static void put_string(const char *text, unsigned char color)
{
    while (*text != '\0')
        put_char(*text++, color);
}

static void put_unsigned_decimal(uint64_t value)
{
    char digits[20];
    unsigned int count = 0;

    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value != 0);

    while (count != 0)
        put_char(digits[--count], 0x0F);
}

static void log_message(const char *tag, unsigned char color,
                        const char *message)
{
    put_string(tag, color);
    put_char(' ', 0x0F);
    put_string(message, 0x0F);
    put_char('\n', 0x0F);
}

void bootitinit_init(void)
{
    cursor = 0;
    for (unsigned int i = 0; i < VGA_CELLS; ++i)
        vga[i] = 0x0F20;
}

void bootitinit_console_write(const char *text, size_t length)
{
    for (size_t i = 0; i < length; ++i)
        put_char(text[i], 0x0F);
}

void bootitinit_info(const char *message)
{
    log_message("[INFO]", 0x0B, message);
}

// is well check that it enough for run
void bootitinit_log_memory_info(uint64_t total_bytes, uint64_t free_bytes)
{
    const uint64_t bytes_per_mib = 1024ULL * 1024ULL;

    put_string("[INFO] RAM managed (max 1 GiB): ", 0x0B);
    put_unsigned_decimal(total_bytes / bytes_per_mib);
    put_string(" MiB total, ", 0x0F);
    put_unsigned_decimal(free_bytes / bytes_per_mib);
    put_string(" MiB free", 0x0F);
    put_char('\n', 0x0F);
}

struct cpuid_values {
    unsigned int eax;
    unsigned int ebx;
    unsigned int ecx;
    unsigned int edx;
};

static struct cpuid_values cpuid(unsigned int leaf)
{
    struct cpuid_values values;

    values.eax = leaf;
    values.ecx = 0;
    __asm__ volatile ("cpuid"
                      : "+a"(values.eax), "=b"(values.ebx),
                        "+c"(values.ecx), "=d"(values.edx));
    return values;
}

void bootitinit_log_cpu_info(void)
{
    struct cpuid_values values = cpuid(0);

    char message[] = "CPU vendor: ............";
    for (unsigned int i = 0; i < 4; ++i) {
        message[12 + i] = (char)(values.ebx >> (i * 8));
        message[16 + i] = (char)(values.edx >> (i * 8));
        message[20 + i] = (char)(values.ecx >> (i * 8));
    }

    bootitinit_info(message);
}

void bootitinit_log_cpu_type(void)
{
    struct cpuid_values extended = cpuid(0x80000000);
    if (extended.eax < 0x80000004) {
        bootitinit_info("CPU Type: unavailable");
        return;
    }

    char message[] = "CPU Type: ................................................";
    for (unsigned int leaf = 0; leaf < 3; ++leaf) {
        struct cpuid_values values = cpuid(0x80000002 + leaf);
        unsigned int words[] = {
            values.eax, values.ebx, values.ecx, values.edx
        };

        for (unsigned int word = 0; word < 4; ++word) {
            for (unsigned int byte = 0; byte < 4; ++byte) {
                unsigned int index = 10 + leaf * 16 + word * 4 + byte;
                message[index] = (char)(words[word] >> (byte * 8));
            }
        }
    }

    unsigned int end = 58;
    while (end > 10 && message[end - 1] == ' ')
        message[--end] = '\0';

    bootitinit_info(message);
}

void bootitinit_ok(const char *message)
{
    log_message("[OK]", 0x0A, message); //green
}

void bootitinit_warn(const char *message)
{
    log_message("[WARN]", 0x0E, message); //yellow
}

void bootitinit_fail(const char *message)
{
    log_message("[FAIL]", 0x0C, message); //red
}

const char *bootitinit_check_vga(void)
{
    unsigned short original = vga[0];
    const unsigned short test_value = 0x0F58;

    vga[0] = test_value;
    bool passed = vga[0] == test_value;
    vga[0] = original;

    return passed ? "ok" : "no"; //check if VGA text memory is accessible
}

bool bootitinit_check(const char *name, const char *result)
{
    bool passed = result != 0 &&
                  result[0] == 'o' &&
                  result[1] == 'k' &&
                  result[2] == '\0';

    if (passed)
        bootitinit_ok(name);
    else
        bootitinit_fail(name);

    return passed;
}
