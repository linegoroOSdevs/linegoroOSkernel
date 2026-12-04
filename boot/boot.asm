; linegoroOS - boot.asm
; GRUB (Multiboot2) enters here in 32-bit protected mode.
; set up paging, enable long mode, and jump into 64-bit C.
bits 32

MB2_MAGIC equ 0xe85250d6 ; a magic number for MB2 (multiboot2) DO DONT CHANGE THIS !!

section .multiboot2
align 8
mb2_start:
    dd MB2_MAGIC                                 
    dd 0                                      ; i386 architecture
    dd mb2_end - mb2_start                 ; header length
    dd -(MB2_MAGIC + 0 + (mb2_end - mb2_start))
    ; request the Multiboot2 memory map tag
    dw 1
    dw 0
    dd 12
    dd 6
    align 8, db 0
    ; end tag
    dw 0
    dw 0
    dd 8
mb2_end:

section .bss
align 4096
global pml4, pdpt, stack_top, boot_magic, boot_info
pml4:  resb 4096
pdpt:  resb 4096
pd:    resb 4096
boot_magic: resd 1
boot_info:  resd 1
stack_bottom: resb 16384
stack_top:

section .rodata
gdt64:
    dq 0
.code: equ $ - gdt64
    dq (1<<43) | (1<<44) | (1<<47) | (1<<53)   ; exec, code, present, 64-bit
    dq 0x00cf92000000ffff                 ; kernel data
    dq 0x00cff2000000ffff                 ; user data, DPL 3
    dq 0x00affa000000ffff                 ; user code, DPL 3, 64-bit
.ptr:
    dw $ - gdt64 - 1
    dq gdt64

section .text
global _start
extern kmain

_start:
    mov esp, stack_top
    mov [boot_magic], eax
    mov [boot_info], ebx

    cmp eax, 0x36d76289          ; multiboot2 bootloader magic
    jne .no_mb2

    ; check CPUID + long mode support
    mov eax, 0x80000000
    cpuid
    cmp eax, 0x80000001
    jb .no_long
    mov eax, 0x80000001
    cpuid
    test edx, 1 << 29
    jz .no_long

    ; identity-map the first 1 GiB using 2 MiB pages
    mov eax, pdpt
    or eax, 0b11
    mov [pml4], eax
    mov eax, pd
    or eax, 0b11
    mov [pdpt], eax
    xor ecx, ecx
.map_pd:
    mov eax, 0x200000
    mul ecx
    or eax, 0b10000011           ; present | writable | huge
    mov [pd + ecx * 8], eax
    inc ecx
    cmp ecx, 512
    jne .map_pd

    mov eax, pml4
    mov cr3, eax

    mov eax, cr4
    or eax, (1 << 5) | (1 << 9) | (1 << 10) ; PAE, OSFXSR, OSXMMEXCPT
    mov cr4, eax

    mov ecx, 0xC0000080          ; EFER
    rdmsr
    or eax, 1 << 8               ; LME
    wrmsr

    mov eax, cr0
    and eax, ~((1 << 2) | (1 << 3)) ; clear EM and TS for FPU/SSE
    or eax, (1 << 1) | (1 << 31) ; MP and paging
    mov cr0, eax

    lgdt [gdt64.ptr]
    jmp gdt64.code:long_mode_start

.no_mb2:
    mov al, 'M'
    jmp .error
.no_long:
    mov al, 'L'
.error:
    mov dword [0xb8000], 0x4f524f45   ; "ER"
    mov dword [0xb8004], 0x4f3a4f52   ; "R:"
    mov byte  [0xb8008], al
    mov byte  [0xb8009], 0x4f
.halt:
    hlt
    jmp .halt

bits 64
long_mode_start:
    xor ax, ax
    mov ss, ax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov edi, [abs boot_magic]
    mov esi, [abs boot_info]
    call kmain
    cli
.hang:
    hlt
    jmp .hang