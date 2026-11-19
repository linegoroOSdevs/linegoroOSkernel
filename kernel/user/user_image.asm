bits 64

section .rodata
align 16
global user_init_elf_start
global user_init_elf_end
global user_hello_elf_start
global user_hello_elf_end
global user_bash_elf_start
global user_bash_elf_end

user_init_elf_start:
    incbin "build/user/init.elf"
user_init_elf_end:

align 16
user_hello_elf_start:
    incbin "build/user/hello.elf"
user_hello_elf_end:

align 16
user_bash_elf_start:
    incbin "build/user/bash.elf"
user_bash_elf_end:
