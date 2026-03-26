# ============================================================
# D4rkOS Makefile - 32-bit Protected Mode Kernel Build
# ============================================================

NASM   = nasm
CC     = clang --target=i386-pc-none-elf
OBJCPY = llvm-objcopy
LLD    = ld.lld

CFLAGS = -ffreestanding -O2 -Wall -Wextra -std=gnu99 -fno-pie -fno-stack-protector -mno-sse -mno-mmx

IMG    = d4rkos.img
BOOT   = boot.bin
SETUP  = setup.bin
KERNEL = kernel.bin

all: $(IMG)

# Stage 1: flat binary MBR
$(BOOT): boot.asm
	$(NASM) -f bin boot.asm -o $(BOOT)

# Stage 2: flat binary setup (16-bit, loaded at 0x0900:0x0000)
$(SETUP): setup.asm
	$(NASM) -f bin setup.asm -o $(SETUP)

# Kernel: ELF -> flat binary at 0x10000
kernel_entry.o: kernel_entry.asm
	$(NASM) -f elf32 kernel_entry.asm -o kernel_entry.o

kernel.o: kernel.c
	$(CC) -c kernel.c -o kernel.o $(CFLAGS)

kernel.elf: kernel_entry.o kernel.o linker.ld
	$(LLD) -m elf_i386 -T linker.ld -o kernel.elf kernel_entry.o kernel.o

$(KERNEL): kernel.elf
	$(OBJCPY) -O binary kernel.elf $(KERNEL)

# Assemble final disk image
$(IMG): $(BOOT) $(SETUP) $(KERNEL)
	python3 mkdisk.py $(IMG) $(BOOT) $(SETUP) $(KERNEL)

clean:
	rm -f *.o *.bin *.elf $(IMG)

QEMU ?= qemu-system-i386

# Launch in QEMU as a hard disk (not floppy)
run: $(IMG)
	$(QEMU) -drive format=raw,file=$(IMG) -m 64M
