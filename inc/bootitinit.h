#ifndef BOOTITINIT_H
#define BOOTITINIT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void bootitinit_init(void);
void bootitinit_console_write(const char *text, size_t length);
void bootitinit_log_cpu_info(void);
void bootitinit_log_cpu_type(void);
void bootitinit_log_memory_info(uint64_t total_bytes, uint64_t free_bytes);
void bootitinit_info(const char *message);
void bootitinit_ok(const char *message);
void bootitinit_warn(const char *message);
void bootitinit_fail(const char *message);
const char *bootitinit_check_vga(void);
bool bootitinit_check(const char *name, const char *result);

#endif
