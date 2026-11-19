#ifndef TTY_H
#define TTY_H

#include <stddef.h>

void tty_init(void);
long tty_read(void *context, size_t offset, void *buffer, size_t count);
long tty_write(void *context, size_t offset, const void *buffer,
               size_t count);

#endif
