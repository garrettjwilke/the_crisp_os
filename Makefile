# the crisp OS — top-level Makefile
#
# Directory layout:
#   scripts/          Host build scripts (toolchain, image & binary builders)
#   docs/help/        help-thingy pages for shell builtins
#   src/boot/         Mac ROM bootloader
#   src/kernel/       the crisp kernel
#   src/api/          Shared OS API & POSIX C library (libcrisp.a)
#   src/apps/<name>/  Standalone OS apps (main.c + help.md, auto-discovered)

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
           -Wall -Wextra -Werror -Isrc/kernel/include
ASFLAGS := -m$(CPU) -Isrc/boot -Isrc/kernel/include

BOOT_BIN     := $(BUILD)/boot.bin
SCSIDRVR_BIN := $(BUILD)/scsidrvr.bin
STAGE2_BIN   := $(BUILD)/stage2.bin
KERNEL_ELF   := $(BUILD)/the_crisp.elf
KERNEL_BIN   := $(BUILD)/the_crisp.bin
DISK_DSK     := $(BUILD)/the_crisp_os.dsk
DISK_HDA     := $(BUILD)/HD00_the_crisp_os.hda
HOME_HDA     := $(BUILD)/HD20_the_crisp_home.hda

KERNEL_ASM_SRCS := \
	src/kernel/arch/m68k/crt0.S \
	src/kernel/arch/m68k/vectors.S \
	src/kernel/arch/m68k/switch.S \
	src/kernel/arch/m68k/asm_fb.S

KERNEL_C_SRCS := \
	src/kernel/main.c \
	src/kernel/kprintf.c \
	src/kernel/shell.c \
	src/kernel/lib/kstring.c \
	src/kernel/mm/kalloc.c \
	src/kernel/proc/proc.c \
	src/kernel/proc/env.c \
	src/kernel/proc/syscall.c \
	src/kernel/drivers/fb_console.c \
	src/kernel/drivers/via.c \
	src/kernel/drivers/scc.c \
	src/kernel/drivers/kbd.c \
	src/kernel/drivers/scsi.c \
	src/kernel/fs/vfs.c \
	src/kernel/fs/devfs.c \
	src/kernel/fs/crispfs.c \
	src/kernel/fs/fat.c

KERNEL_OBJS := \
	$(patsubst %.S,$(BUILD)/%.o,$(KERNEL_ASM_SRCS)) \
	$(patsubst %.c,$(BUILD)/%.o,$(KERNEL_C_SRCS))

# Auto-discover every app folder in src/apps/<name>/ containing main.c
APP_SRCS    := $(wildcard src/apps/*/main.c)
APP_NAMES   := $(patsubst src/apps/%/main.c,%,$(APP_SRCS))
APP_TARGETS := $(addprefix $(BUILD)/bin/,$(APP_NAMES))
HELP_DOCS   := $(wildcard docs/help/*.md) $(wildcard src/apps/*/help.md)

LIBGCC   := $(shell $(CC) -m$(CPU) -print-libgcc-file-name)
LIBCRISP := $(BUILD)/libcrisp.a

.PHONY: all clean distclean check-toolchain size disasm

all: check-toolchain $(DISK_DSK) $(DISK_HDA) $(HOME_HDA) size

check-toolchain:
	@./scripts/setup-toolchain.sh --check "$(TOOLCHAIN)"

$(BUILD):
	@mkdir -p $(BUILD)

# ---- Bootloader (src/boot/) ----

$(BUILD)/boot.o: src/boot/boot.S src/boot/layout.h | $(BUILD)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BOOT_BIN): $(BUILD)/boot.o
	$(LD) -Ttext=0x0000 --oformat=binary $< -o $@

$(BUILD)/scsidrvr.o: src/boot/scsidrvr.S | $(BUILD)
	$(CC) $(ASFLAGS) -c $< -o $@

$(SCSIDRVR_BIN): $(BUILD)/scsidrvr.o
	$(LD) -Ttext=0x0000 --oformat=binary $< -o $@

$(BUILD)/stage2.o: src/boot/stage2.S src/boot/layout.h | $(BUILD)
	$(CC) $(ASFLAGS) -c $< -o $@

$(STAGE2_BIN): $(BUILD)/stage2.o
	$(LD) -Ttext=0x3C0000 --oformat=binary $< -o $@

# ---- the crisp kernel (src/kernel/) ----

$(BUILD)/%.o: %.S | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BUILD)/%.o: %.c | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(KERNEL_ELF): $(KERNEL_OBJS) src/kernel/kernel.ld
	$(LD) --no-warn-rwx-segments -T src/kernel/kernel.ld -Map=$(BUILD)/the_crisp.map \
		$(KERNEL_OBJS) $(LIBGCC) -o $@

$(KERNEL_BIN): $(KERNEL_ELF)
	$(OBJCOPY) -O binary $< $@

# ---- the crisp shared API & POSIX library (src/api/) ----

APP_CFLAGS := -m$(CPU) -O2 -ffreestanding -fno-builtin -fno-stack-protector \
              -fno-store-merging -fomit-frame-pointer -Wall -Wextra -Werror \
              -Isrc/api/include -Isrc/api -Isrc/kernel/include

$(BUILD)/src/api/crt0.o: src/api/crt0.S | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BUILD)/src/api/asm_mem.o: src/api/asm_mem.S | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BUILD)/src/api/posix_libc.o: src/api/posix_libc.c | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(LIBCRISP): $(BUILD)/src/api/posix_libc.o $(BUILD)/src/api/asm_mem.o
	$(AR) rcs $@ $^

# ---- Standalone OS apps (src/apps/<name>/) ----

$(BUILD)/bin/%: src/apps/%/main.c $(BUILD)/src/api/crt0.o $(LIBCRISP) src/api/app.ld scripts/elf2crisp.py
	@mkdir -p $(BUILD)/bin $(BUILD)/src/apps/$*
	$(CC) $(APP_CFLAGS) -c $< -o $(BUILD)/src/apps/$*/main.o
	$(LD) -q --no-warn-rwx-segments -T src/api/app.ld \
		$(BUILD)/src/api/crt0.o $(BUILD)/src/apps/$*/main.o $(LIBCRISP) $(LIBGCC) \
		-o $(BUILD)/src/apps/$*/$*.elf
	python3 scripts/elf2crisp.py $(BUILD)/src/apps/$*/$*.elf $@

# ---- Disk images ----

ROOTFS_IMG := $(BUILD)/rootfs.crispfs

$(ROOTFS_IMG): scripts/mkcrispfs.py $(APP_TARGETS) $(HELP_DOCS) | $(BUILD)
	python3 scripts/mkcrispfs.py \
		--out $(ROOTFS_IMG) \
		--blocks 8192 \
		--bin-dir $(BUILD)/bin \
		--help-dir docs/help \
		--apps-dir src/apps

$(DISK_DSK) $(DISK_HDA): $(BOOT_BIN) $(SCSIDRVR_BIN) $(STAGE2_BIN) $(KERNEL_BIN) $(ROOTFS_IMG) scripts/mkimage.py
	python3 scripts/mkimage.py \
		--boot $(BOOT_BIN) \
		--scsidrvr $(SCSIDRVR_BIN) \
		--stage2 $(STAGE2_BIN) \
		--kernel $(KERNEL_BIN) \
		--rootfs $(ROOTFS_IMG) \
		--dsk $(DISK_DSK) \
		--hda $(DISK_HDA)

# Dedicated home disk: created ONLY if missing so OS rebuilds never wipe user data!
$(HOME_HDA): scripts/mkcrispfs.py | $(BUILD)
	@if [ ! -f "$(HOME_HDA)" ]; then \
		python3 scripts/mkcrispfs.py --out "$(HOME_HDA)" --blocks 16384 --inodes 1024 --empty; \
	fi

size: $(KERNEL_ELF) $(KERNEL_BIN)
	@$(SIZE) $(KERNEL_ELF)
	@ls -lh $(KERNEL_BIN) $(DISK_DSK) $(DISK_HDA) $(HOME_HDA)

disasm: $(KERNEL_ELF)
	$(OBJDUMP) -d -S $(KERNEL_ELF) | less

# clean rebuilds the OS while preserving HD20_the_crisp_home.hda!
clean:
	rm -rf $(BUILD)/src $(BUILD)/bin $(BUILD)/*.o $(BUILD)/*.bin \
		$(BUILD)/*.elf $(BUILD)/*.map $(BUILD)/rootfs.crispfs $(DISK_DSK) $(DISK_HDA)

# distclean removes everything including HD20_the_crisp_home.hda
distclean:
	rm -rf $(BUILD)
