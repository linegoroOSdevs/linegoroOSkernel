bits 64

section .rodata
align 16
global user_init_elf_start
global user_init_elf_end
global user_hello_elf_start
global user_hello_elf_end
global user_panicnow_elf_start
global user_panicnow_elf_end
global user_ps_elf_start
global user_ps_elf_end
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
user_panicnow_elf_start:
    incbin "build/user/panicNOW.elf"
user_panicnow_elf_end:

align 16
user_ps_elf_start:
    incbin "build/user/ps.elf"
user_ps_elf_end:

align 16
user_bash_elf_start:
    incbin "build/user/bash.elf"
user_bash_elf_end:
