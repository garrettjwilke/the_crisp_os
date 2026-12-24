# the crisp OS — top-level Makefile

TOOLCHAIN ?= $(HOME)/build/m68k-gcc-toolchain
CROSS     := $(TOOLCHAIN)/bin/m68k-elf-

CC      := $(CROSS)gcc
AS      := $(CROSS)as
AR      := $(CROSS)ar
LD      := $(CROSS)ld
OBJCOPY := $(CROSS)objcopy
OBJDUMP := $(CROSS)objdump
SIZE    := $(CROSS)size

CPU     ?= 68000
BUILD   := build

CFLAGS  := -m$(CPU) -O2 -ffreestanding -fno-builtin -fno-stack-protector \
           -fno-store-merging -fomit-frame-pointer --param=min-pagesize=0 \
           -Wall -Wextra -Werror -Ikernel/include
ASFLAGS := -m$(CPU) -Iboot -Ikernel/include

BOOT_BIN     := $(BUILD)/boot.bin
SCSIDRVR_BIN := $(BUILD)/scsidrvr.bin
STAGE2_BIN   := $(BUILD)/stage2.bin
KERNEL_ELF   := $(BUILD)/the_crisp.elf
KERNEL_BIN   := $(BUILD)/the_crisp.bin
DISK_DSK     := $(BUILD)/the_crisp_os.dsk
DISK_HDA     := $(BUILD)/HD00_the_crisp_os.hda
HOME_HDA     := $(BUILD)/HD20_the_crisp_home.hda

KERNEL_ASM_SRCS := \
	kernel/arch/m68k/crt0.S \
	kernel/arch/m68k/vectors.S \
	kernel/arch/m68k/switch.S \
	kernel/arch/m68k/asm_fb.S

KERNEL_C_SRCS := \
	kernel/main.c \
	kernel/kprintf.c \
	kernel/shell.c \
	kernel/lib/kstring.c \
	kernel/mm/kalloc.c \
	kernel/proc/proc.c \
	kernel/proc/env.c \
	kernel/proc/syscall.c \
	kernel/drivers/fb_console.c \
	kernel/drivers/via.c \
	kernel/drivers/scc.c \
	kernel/drivers/kbd.c \
	kernel/drivers/scsi.c \
	kernel/fs/vfs.c \
	kernel/fs/devfs.c \
	kernel/fs/crispfs.c \
	kernel/fs/fat.c

KERNEL_OBJS := \
	$(patsubst %.S,$(BUILD)/%.o,$(KERNEL_ASM_SRCS)) \
	$(patsubst %.c,$(BUILD)/%.o,$(KERNEL_C_SRCS))

LIBGCC := $(shell $(CC) -m$(CPU) -print-libgcc-file-name)

.PHONY: all clean distclean check-toolchain size disasm

all: check-toolchain $(DISK_DSK) $(DISK_HDA) $(HOME_HDA) size

check-toolchain:
	@./scripts/setup-toolchain.sh --check "$(TOOLCHAIN)"

$(BUILD):
	@mkdir -p $(BUILD)

# ---- Bootloader ----

$(BUILD)/boot.o: boot/boot.S boot/layout.h | $(BUILD)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BOOT_BIN): $(BUILD)/boot.o
	$(LD) -Ttext=0x0000 --oformat=binary $< -o $@

$(BUILD)/scsidrvr.o: boot/scsidrvr.S | $(BUILD)
	$(CC) $(ASFLAGS) -c $< -o $@

$(SCSIDRVR_BIN): $(BUILD)/scsidrvr.o
	$(LD) -Ttext=0x0000 --oformat=binary $< -o $@

$(BUILD)/stage2.o: boot/stage2.S boot/layout.h | $(BUILD)
	$(CC) $(ASFLAGS) -c $< -o $@

$(STAGE2_BIN): $(BUILD)/stage2.o
	$(LD) -Ttext=0x3C0000 --oformat=binary $< -o $@

# ---- the crisp kernel ----

$(BUILD)/%.o: %.S | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BUILD)/%.o: %.c | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(KERNEL_ELF): $(KERNEL_OBJS) kernel/kernel.ld
	$(LD) --no-warn-rwx-segments -T kernel/kernel.ld -Map=$(BUILD)/the_crisp.map $(KERNEL_OBJS) $(LIBGCC) -o $@

$(KERNEL_BIN): $(KERNEL_ELF)
	$(OBJCOPY) -O binary $< $@

# ---- Userland POSIX libcrisp.a & standalone /bin CRX1 apps ----

USER_CFLAGS := -m$(CPU) -O2 -ffreestanding -fno-builtin -fno-stack-protector \
               -fno-store-merging -fomit-frame-pointer -Wall -Wextra -Werror \
               -Iuser/include -Iuser/libc -Ikernel/include

USER_BINS := hello free bench sh edit setup
USER_BIN_TARGETS := $(addprefix $(BUILD)/bin/,$(USER_BINS))
LIBCRISP := $(BUILD)/libcrisp.a

$(BUILD)/user/libc/crt0.o: user/libc/crt0.S | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BUILD)/user/libc/posix_libc.o: user/libc/posix_libc.c | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@

$(LIBCRISP): $(BUILD)/user/libc/posix_libc.o
	$(AR) rcs $@ $<

$(BUILD)/bin/%: user/bin/%.c $(BUILD)/user/libc/crt0.o $(LIBCRISP) user/user.ld tools/elf2crisp.py
	@mkdir -p $(BUILD)/bin $(BUILD)/user/bin
	$(CC) $(USER_CFLAGS) -c $< -o $(BUILD)/user/bin/$*.o
	$(LD) -q --no-warn-rwx-segments -T user/user.ld \
		$(BUILD)/user/libc/crt0.o $(BUILD)/user/bin/$*.o $(LIBCRISP) $(LIBGCC) \
		-o $(BUILD)/user/bin/$*.elf
	python3 tools/elf2crisp.py $(BUILD)/user/bin/$*.elf $@

# ---- Disk images ----

ROOTFS_IMG := $(BUILD)/rootfs.crispfs

$(ROOTFS_IMG): tools/mkcrispfs.py $(USER_BIN_TARGETS) | $(BUILD)
	python3 tools/mkcrispfs.py --out $(ROOTFS_IMG) --blocks 8192 --bin-dir $(BUILD)/bin

$(DISK_DSK) $(DISK_HDA): $(BOOT_BIN) $(SCSIDRVR_BIN) $(STAGE2_BIN) $(KERNEL_BIN) $(ROOTFS_IMG) boot/mkimage.py
	python3 boot/mkimage.py \
		--boot $(BOOT_BIN) \
		--scsidrvr $(SCSIDRVR_BIN) \
		--stage2 $(STAGE2_BIN) \
		--kernel $(KERNEL_BIN) \
		--rootfs $(ROOTFS_IMG) \
		--dsk $(DISK_DSK) \
		--hda $(DISK_HDA)

# Dedicated home disk: created ONLY if missing so OS rebuilds never wipe user data!
$(HOME_HDA): tools/mkcrispfs.py | $(BUILD)
	@if [ ! -f "$(HOME_HDA)" ]; then \
		python3 tools/mkcrispfs.py --out "$(HOME_HDA)" --blocks 16384 --inodes 1024 --empty; \
	fi

size: $(KERNEL_ELF) $(KERNEL_BIN)
	@$(SIZE) $(KERNEL_ELF)
	@ls -lh $(KERNEL_BIN) $(DISK_DSK) $(DISK_HDA) $(HOME_HDA)

disasm: $(KERNEL_ELF)
	$(OBJDUMP) -d -S $(KERNEL_ELF) | less

# clean rebuilds the OS while preserving HD20_the_crisp_home.hda!
clean:
	rm -rf $(BUILD)/kernel $(BUILD)/user $(BUILD)/bin $(BUILD)/*.o $(BUILD)/*.bin \
		$(BUILD)/*.elf $(BUILD)/*.map $(BUILD)/rootfs.crispfs $(DISK_DSK) $(DISK_HDA)

# distclean removes everything including HD20_the_crisp_home.hda
distclean:
	rm -rf $(BUILD)
