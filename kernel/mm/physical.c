#include "memory.h"

#include <stdbool.h>

#define MULTIBOOT2_BOOTLOADER_MAGIC 0x36D76289u
#define MULTIBOOT2_TAG_END 0u
#define MULTIBOOT2_TAG_MMAP 6u
#define MAX_PHYSICAL_ADDRESS 0x40000000ULL
#define MAX_FRAME_COUNT (MAX_PHYSICAL_ADDRESS / MEMORY_PAGE_SIZE)
#define BITMAP_SIZE (MAX_FRAME_COUNT / 8u)
#define RESERVED_LOW_MEMORY 0x100000ULL

struct multiboot2_tag {
    uint32_t type;
    uint32_t size;
};

struct multiboot2_mmap_tag {
    struct multiboot2_tag tag;
    uint32_t entry_size;
    uint32_t entry_version;
};

struct multiboot2_mmap_entry {
    uint64_t base_address;
    uint64_t length;
    uint32_t type;
    uint32_t reserved;
};

struct multiboot2_info {
    uint32_t total_size;
    uint32_t reserved;
};

static unsigned char usable_frames[BITMAP_SIZE];
static unsigned char allocated_frames[BITMAP_SIZE];
static size_t total_frame_count;
static size_t free_frame_count;
static size_t allocation_cursor;
static bool initialized;

extern unsigned char __kernel_start[];
extern unsigned char __kernel_end[];

_Static_assert(sizeof(struct multiboot2_tag) == 8,
               "unexpected Multiboot2 tag layout");
_Static_assert(sizeof(struct multiboot2_mmap_entry) == 24,
               "unexpected Multiboot2 memory-map entry layout");
_Static_assert(BITMAP_SIZE * 8u == MAX_FRAME_COUNT,
               "frame bitmap must cover the identity map");

static bool frame_bit(const unsigned char *bitmap, size_t frame)
{
    return (bitmap[frame / 8u] & (1u << (frame % 8u))) != 0;
}

static void set_frame_bit(unsigned char *bitmap, size_t frame, bool value)
{
    unsigned char mask = (unsigned char)(1u << (frame % 8u));
    if (value)
        bitmap[frame / 8u] |= mask;
    else
        bitmap[frame / 8u] &= (unsigned char)~mask;
}

static void mark_usable_range(uint64_t base, uint64_t length)
{
    if (length == 0 || base >= MAX_PHYSICAL_ADDRESS ||
        length > UINT64_MAX - base)
        return;

    uint64_t end = base + length;
    if (end > MAX_PHYSICAL_ADDRESS)
        end = MAX_PHYSICAL_ADDRESS;

    uint64_t first = (base + MEMORY_PAGE_SIZE - 1u) /
                     MEMORY_PAGE_SIZE;
    uint64_t limit = end / MEMORY_PAGE_SIZE;
    if (first > MAX_FRAME_COUNT)
        return;

    for (size_t frame = (size_t)first;
         frame < (size_t)limit;
         ++frame) {
        if (!frame_bit(usable_frames, frame)) {
            set_frame_bit(usable_frames, frame, true);
            ++total_frame_count;
            ++free_frame_count;
        }
    }
}

static void reserve_range(uint64_t base, uint64_t length)
{
    if (length == 0 || base >= MAX_PHYSICAL_ADDRESS ||
        length > UINT64_MAX - base)
        return;

    uint64_t end = base + length;
    if (end > MAX_PHYSICAL_ADDRESS)
        end = MAX_PHYSICAL_ADDRESS;
    size_t first = (size_t)(base / MEMORY_PAGE_SIZE);
    size_t limit = (size_t)((end + MEMORY_PAGE_SIZE - 1u) /
                            MEMORY_PAGE_SIZE);

    for (size_t frame = first; frame < limit; ++frame) {
        if (frame_bit(usable_frames, frame) &&
            !frame_bit(allocated_frames, frame)) {
            set_frame_bit(allocated_frames, frame, true);
            --free_frame_count;
        }
    }
}

static int parse_memory_map(uintptr_t info_address, uint32_t *info_size)
{
    if (info_address == 0 ||
        info_address > MAX_PHYSICAL_ADDRESS - sizeof(struct multiboot2_info))
        return -1;

    const struct multiboot2_info *info =
        (const struct multiboot2_info *)info_address;
    if (info->total_size < sizeof(*info) + sizeof(struct multiboot2_tag) ||
        info->total_size > MAX_PHYSICAL_ADDRESS - info_address)
        return -1;

    *info_size = info->total_size;
    uint32_t offset = sizeof(*info);
    bool found_memory_map = false;
    bool found_end_tag = false;

    while (offset <= info->total_size - sizeof(struct multiboot2_tag)) {
        const struct multiboot2_tag *tag =
            (const struct multiboot2_tag *)(info_address + offset);
        if (tag->size < sizeof(*tag) ||
            tag->size > info->total_size - offset)
            return -1;

        if (tag->type == MULTIBOOT2_TAG_END) {
            if (tag->size != sizeof(*tag))
                return -1;
            found_end_tag = true;
            break;
        }

        if (tag->type == MULTIBOOT2_TAG_MMAP) {
            if (tag->size < sizeof(struct multiboot2_mmap_tag))
                return -1;
            const struct multiboot2_mmap_tag *memory_map =
                (const struct multiboot2_mmap_tag *)tag;
            if (memory_map->entry_size <
                    sizeof(struct multiboot2_mmap_entry) ||
                (memory_map->entry_size & 7u) != 0 ||
                memory_map->entry_version != 0)
                return -1;

            uint32_t entries_size =
                tag->size - sizeof(struct multiboot2_mmap_tag);
            if (entries_size % memory_map->entry_size != 0)
                return -1;

            uint32_t entry_offset = sizeof(struct multiboot2_mmap_tag);
            while (entry_offset < tag->size) {
                const struct multiboot2_mmap_entry *entry =
                    (const struct multiboot2_mmap_entry *)(
                        (uintptr_t)tag + entry_offset);
                if (entry->type == 1u)
                    mark_usable_range(entry->base_address, entry->length);
                entry_offset += memory_map->entry_size;
            }
            found_memory_map = true;
        }

        uint32_t next_offset = offset + tag->size;
        if (next_offset > UINT32_MAX - 7u)
            return -1;
        offset = (next_offset + 7u) & ~7u;
    }

    if (!found_end_tag || !found_memory_map || total_frame_count == 0)
        return -1;
    return 0;
}

int memory_init(uint32_t multiboot_magic, uintptr_t info_address)
{
    initialized = false;
    total_frame_count = 0;
    free_frame_count = 0;
    allocation_cursor = 0;
    for (size_t i = 0; i < BITMAP_SIZE; ++i) {
        usable_frames[i] = 0;
        allocated_frames[i] = 0;
    }

    if (multiboot_magic != MULTIBOOT2_BOOTLOADER_MAGIC)
        return -1;

    uint32_t info_size;
    if (parse_memory_map(info_address, &info_size) != 0)
        return -1;

    reserve_range(0, RESERVED_LOW_MEMORY);
    reserve_range((uintptr_t)__kernel_start,
                  (uintptr_t)__kernel_end - (uintptr_t)__kernel_start);
    reserve_range(info_address, info_size);
    if (free_frame_count == 0)
        return -1;

    allocation_cursor = RESERVED_LOW_MEMORY / MEMORY_PAGE_SIZE;
    initialized = true;
    return 0;
}

void *memory_alloc_page(void)
{
    if (!initialized)
        return 0;

    for (size_t checked = 0; checked < MAX_FRAME_COUNT; ++checked) {
        size_t frame = (allocation_cursor + checked) % MAX_FRAME_COUNT;
        if (frame_bit(usable_frames, frame) &&
            !frame_bit(allocated_frames, frame)) {
            set_frame_bit(allocated_frames, frame, true);
            --free_frame_count;
            allocation_cursor = (frame + 1u) % MAX_FRAME_COUNT;

            unsigned char *page =
                (unsigned char *)(frame * MEMORY_PAGE_SIZE);
            for (size_t i = 0; i < MEMORY_PAGE_SIZE; ++i)
                page[i] = 0;
            return page;
        }
    }
    return 0;
}

int memory_free_page(void *page)
{
    uintptr_t address = (uintptr_t)page;
    if (!initialized || address >= MAX_PHYSICAL_ADDRESS ||
        (address & (MEMORY_PAGE_SIZE - 1u)) != 0)
        return -1;

    size_t frame = address / MEMORY_PAGE_SIZE;
    if (!frame_bit(usable_frames, frame) ||
        !frame_bit(allocated_frames, frame))
        return -1;

    set_frame_bit(allocated_frames, frame, false);
    ++free_frame_count;
    if (frame < allocation_cursor)
        allocation_cursor = frame;
    return 0;
}

size_t memory_total_pages(void)
{
    return total_frame_count;
}

size_t memory_free_pages(void)
{
    return free_frame_count;
}
