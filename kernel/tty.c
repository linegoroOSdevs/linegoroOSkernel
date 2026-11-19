#include "tty.h"

#include "bootitinit.h"
#include "keyboard.h"
#include "process.h"

#include <stdbool.h>

#define TTY_LINE_CAPACITY 128

static char line_buffer[TTY_LINE_CAPACITY];
static size_t line_length;
static size_t line_offset;
static bool line_ready;

void tty_init(void)
{
    keyboard_init();
    line_length = 0;
    line_offset = 0;
    line_ready = false;
}

long tty_read(void *context, size_t offset, void *buffer, size_t count)
{
    (void)context;
    (void)offset;
    if (count != 0 && buffer == 0)
        return -1;
    if (count == 0)
        return 0;
    if (process_getpgrp() != process_tty_foreground_pgrp()) {
        process_kill((int64_t)process_getpid(), 21);
        return -4;
    }

    while (!line_ready) {
        char character = keyboard_read_char();
        if (character == '\x03' || character == '\x1A') {
            line_length = 0;
            line_offset = 0;
            line_ready = false;
            int signal = character == '\x03' ? 2 : 20;
            bootitinit_console_write(character == '\x03' ? "^C\n" : "^Z\n",
                                     3);
            process_signal_group(process_tty_foreground_pgrp(), signal);
            return -4;
        }
        if (character == '\b') {
            if (line_length > 0) {
                --line_length;
                bootitinit_console_write("\b \b", 3);
            }
            continue;
        }

        if (character == '\n') {
            line_buffer[line_length++] = '\n';
            bootitinit_console_write("\n", 1);
            line_ready = true;
            break;
        }

        if (character >= 32 && character < 127 &&
            line_length < TTY_LINE_CAPACITY - 1) {
            line_buffer[line_length++] = character;
            bootitinit_console_write(&character, 1);
        }
    }

    size_t available = line_length - line_offset;
    size_t bytes = count < available ? count : available;
    char *destination = (char *)buffer;
    for (size_t i = 0; i < bytes; ++i)
        destination[i] = line_buffer[line_offset + i];
    line_offset += bytes;

    if (line_offset == line_length) {
        line_length = 0;
        line_offset = 0;
        line_ready = false;
    }

    return (long)bytes;
}

long tty_write(void *context, size_t offset, const void *buffer, size_t count)
{
    (void)context;
    (void)offset;
    if (count != 0 && buffer == 0)
        return -1;

    bootitinit_console_write((const char *)buffer, count);
    return (long)count;
}
