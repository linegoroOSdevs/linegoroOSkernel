#ifndef MEMORY_H
#define MEMORY_H

#include <stddef.h>
#include <stdint.h>

#define MEMORY_PAGE_SIZE 4096u

int memory_init(uint32_t multiboot_magic, uintptr_t info_address);
void *memory_alloc_page(void);
int memory_free_page(void *page);
size_t memory_total_pages(void);
size_t memory_free_pages(void);

#endif
