#include "keyboard.h"

#include <stdbool.h>

static bool left_shift;
static bool right_shift;
static bool left_control;
static bool caps_lock;
static bool caps_down;
static bool extended_scancode;

static const char normal_map[128] = {
    [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4',
    [0x06] = '5', [0x07] = '6', [0x08] = '7', [0x09] = '8',
    [0x0A] = '9', [0x0B] = '0', [0x0C] = '-', [0x0D] = '=',
    [0x0F] = '\t',
    [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r',
    [0x14] = 't', [0x15] = 'y', [0x16] = 'u', [0x17] = 'i',
    [0x18] = 'o', [0x19] = 'p', [0x1A] = '[', [0x1B] = ']',
    [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f',
    [0x22] = 'g', [0x23] = 'h', [0x24] = 'j', [0x25] = 'k',
    [0x26] = 'l', [0x27] = ';', [0x28] = '\'', [0x29] = '`',
    [0x2B] = '\\',
    [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v',
    [0x30] = 'b', [0x31] = 'n', [0x32] = 'm', [0x33] = ',',
    [0x34] = '.', [0x35] = '/', [0x39] = ' '
};

static const char shifted_map[128] = {
    [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$',
    [0x06] = '%', [0x07] = '^', [0x08] = '&', [0x09] = '*',
    [0x0A] = '(', [0x0B] = ')', [0x0C] = '_', [0x0D] = '+',
    [0x0F] = '\t',
    [0x10] = 'Q', [0x11] = 'W', [0x12] = 'E', [0x13] = 'R',
    [0x14] = 'T', [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I',
    [0x18] = 'O', [0x19] = 'P', [0x1A] = '{', [0x1B] = '}',
    [0x1E] = 'A', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F',
    [0x22] = 'G', [0x23] = 'H', [0x24] = 'J', [0x25] = 'K',
    [0x26] = 'L', [0x27] = ':', [0x28] = '"', [0x29] = '~',
    [0x2B] = '|',
    [0x2C] = 'Z', [0x2D] = 'X', [0x2E] = 'C', [0x2F] = 'V',
    [0x30] = 'B', [0x31] = 'N', [0x32] = 'M', [0x33] = '<',
    [0x34] = '>', [0x35] = '?', [0x39] = ' '
};

static unsigned char inb(unsigned short port)
{
    unsigned char value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void outb(unsigned short port, unsigned char value)
{
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static bool keyboard_wait_input_clear(void)
{
    for (unsigned int i = 0; i < 1000000; ++i) {
        if ((inb(0x64) & 2u) == 0)
            return true;
        __asm__ volatile ("pause");
    }
    return false;
}

static int keyboard_wait_ack(void)
{
    for (unsigned int i = 0; i < 1000000; ++i) {
        if ((inb(0x64) & 1u) != 0) {
            unsigned char response = inb(0x60);
            if (response == 0xFA)
                return 1;
            if (response == 0xFE)
                return 0;
        }
        __asm__ volatile ("pause");
    }
    return -1;
}

static bool keyboard_send_command_byte(unsigned char value)
{
    for (unsigned int attempt = 0; attempt < 3; ++attempt) {
        if (!keyboard_wait_input_clear())
            return false;
        outb(0x60, value);

        int response = keyboard_wait_ack();
        if (response > 0)
            return true;
        if (response < 0)
            return false;
    }
    return false;
}

static bool keyboard_set_leds(unsigned char leds)
{
    return keyboard_send_command_byte(0xED) &&
           keyboard_send_command_byte(leds);
}

static void keyboard_panic_delay(unsigned int units)
{
    for (unsigned int unit = 0; unit < units; ++unit) {
        for (volatile unsigned int i = 0; i < 10000000; ++i)
            __asm__ volatile ("pause");
    }
}

_Noreturn void keyboard_panic_blink(void)
{
    const unsigned char leds_on = 0x07;
    for (;;) {
        (void)keyboard_set_leds(leds_on);
        keyboard_panic_delay(3);
        (void)keyboard_set_leds(0);
        keyboard_panic_delay(3);
    }
}

void keyboard_init(void)
{
    left_shift = false;
    right_shift = false;
    left_control = false;
    caps_lock = false;
    caps_down = false;
    extended_scancode = false;
}

char keyboard_read_char(void)
{
    for (;;) {
        if ((inb(0x64) & 1u) == 0) {
            __asm__ volatile ("pause");
            continue;
        }

        unsigned char scancode = inb(0x60);
        if (scancode == 0xE0) {
            extended_scancode = true;
            continue;
        }
        if (extended_scancode) {
            extended_scancode = false;
            continue;
        }

        bool released = (scancode & 0x80u) != 0;
        unsigned char key = scancode & 0x7Fu;
        if (key == 0x2A) {
            left_shift = !released;
            continue;
        }
        if (key == 0x36) {
            right_shift = !released;
            continue;
        }
        if (key == 0x1D) {
            left_control = !released;
            continue;
        }
        if (key == 0x3A) {
            if (!released && !caps_down)
                caps_lock = !caps_lock;
            caps_down = !released;
            continue;
        }
        if (released)
            continue;
        if (left_control && key == 0x2E)
            return '\x03';
        if (left_control && key == 0x2C)
            return '\x1A';
        if (key == 0x1C)
            return '\n';
        if (key == 0x0E)
            return '\b';

        char character = normal_map[key];
        if (character >= 'a' && character <= 'z') {
            if ((left_shift || right_shift) != caps_lock)
                character = (char)(character - 'a' + 'A');
        } else if (left_shift || right_shift) {
            character = shifted_map[key];
        }

        if (character != '\0')
            return character;
    }
}
