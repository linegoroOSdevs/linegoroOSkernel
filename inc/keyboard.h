#ifndef KEYBOARD_H
#define KEYBOARD_H

void keyboard_init(void);
char keyboard_read_char(void);
_Noreturn void keyboard_panic_blink(void);

#endif
