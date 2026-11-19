OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(_start)

PHDRS
{
    text PT_LOAD FILEHDR PHDRS FLAGS(5);
    data PT_LOAD FLAGS(6);
    tls PT_TLS FLAGS(4);
}

SECTIONS
{
    . = 0x40000000 + SIZEOF_HEADERS;

    .text :
    {
        *(.text .text.*)
        *(.init)
        *(.fini)
    } :text

    .rodata :
    {
        *(.rodata .rodata.*)
        *(.eh_frame .eh_frame.*)
    } :text

    . = ALIGN(0x1000);

    .tdata :
    {
        *(.tdata .tdata.*)
    } :data :tls

    .data :
    {
        *(.data.rel.ro .data.rel.ro.*)
        *(.data .data.*)
        *(.sdata .sdata.*)
        *(.got .got.*)
        *(.preinit_array)
        *(.init_array .init_array.*)
        *(.fini_array .fini_array.*)
    } :data

    .bss (NOLOAD) :
    {
        *(COMMON)
        *(.bss .bss.*)
        *(.sbss .sbss.*)
    } :data :tls

    /DISCARD/ :
    {
        *(.eh_frame .eh_frame.*)
        *(.note .note.*)
        *(.comment)
    }
}
