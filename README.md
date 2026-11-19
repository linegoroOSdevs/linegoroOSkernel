# linegoroOS

linegoroOS is an experimental 64-bit x86 operating-system kernel built with
Multiboot2 and GRUB. It currently includes VGA text output, PS/2 keyboard
input, a physical memory allocator, virtual file system devices, basic
process/syscall support, user-mode programs, and a statically linked GNU Bash.

## Status

This is a test/development build (`A0.12`). The kernel is not feature-complete
and should not be used for production or as a security boundary.

## Requirements

The build is intended for a POSIX-like environment, such as Linux or WSL:

- GCC
- GNU LD
- NASM
- GRUB tools (`grub-mkrescue`, `grub-file`)
- QEMU x86_64
- GNU Make
- musl-gcc
- curl, tar, bison, and strip
- An ISO-generation environment with the standard xorriso dependencies

On Debian/Ubuntu-like systems, a typical toolchain package set is:

```sh
sudo apt install build-essential nasm grub-pc-bin grub-common xorriso \
  qemu-system-x86 musl-tools musl-dev curl bison
```

## Build

From the project root:

```sh
make
```

Build and run the bootable image:

```sh
make iso
make run
```

Show available targets:

```sh
make help
```

Remove generated kernels, objects, ISO staging files, and the ISO:

```sh
make clean
```

The Bash 5.3 source archive is downloaded once into `build/bash-5.3.tar.gz`
and used to produce `build/user/bash.elf`.

## Project layout

- `boot/` - boot assembly and GRUB configuration
- `kernel/` - kernel, filesystem, memory, process, and user-mode sources
- `inc/` - public kernel headers
- `user/` - init and standalone user programs
- `tools/` - auxiliary build scripts
- `build/` - generated objects and executables
- `iso_root/` - generated ISO staging directory

## License

The linegoroOS source code is licensed under the BSD 2-Clause License. See
[LICENSE](LICENSE).

Third-party software, including GNU Bash and musl, retains its own license.
See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
