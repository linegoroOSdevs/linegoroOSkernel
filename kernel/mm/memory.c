#include <stddef.h>

void *memset(void *destination, int value, size_t count)
{
    volatile unsigned char *dest = (volatile unsigned char *)destination;

    for (size_t i = 0; i < count; ++i)
        dest[i] = (unsigned char)value;

    return destination;
}

void *memcpy(void *destination, const void *source, size_t count)
{
    unsigned char *dest = (unsigned char *)destination;
    const unsigned char *src = (const unsigned char *)source;

    for (size_t i = 0; i < count; ++i)
        ((volatile unsigned char *)dest)[i] =
            ((const volatile unsigned char *)src)[i];

    return destination;
}
