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
OBJROOT := $(BUILD)/obj_$(CPU)

ifeq ($(CPU),68020)
  HDA_NAME := HD00_the_crisp_os_020.hda
  DSK_NAME := the_crisp_os_020.dsk
else
  HDA_NAME := HD00_the_crisp_os.hda
  DSK_NAME := the_crisp_os.dsk
endif

CFLAGS  := -m$(CPU) -O2 -ffreestanding -fno-builtin -fno-stack-protector \
           -fno-store-merging -fomit-frame-pointer --param=min-pagesize=0 \
           -Wall -Wextra -Werror -Isrc/kernel/include \
           -Isrc/kernel/net -Isrc/kernel/net/lwip/include
ASFLAGS := -m$(CPU) -Isrc/boot -Isrc/kernel/include
BOOT_ASFLAGS := -m68000 -Isrc/boot -Isrc/kernel/include

BOOT_BIN     := $(OBJROOT)/boot.bin
SCSIDRVR_BIN := $(OBJROOT)/scsidrvr.bin
STAGE2_BIN   := $(OBJROOT)/stage2.bin
KERNEL_ELF   := $(OBJROOT)/the_crisp.elf
KERNEL_BIN   := $(OBJROOT)/the_crisp.bin
DISK_DSK     := $(BUILD)/$(DSK_NAME)
DISK_HDA     := $(BUILD)/$(HDA_NAME)
HOME_HDA     := $(BUILD)/HD20_the_crisp_home.hda

KERNEL_ASM_SRCS := \
	src/kernel/arch/m68k/crt0.S \
	src/kernel/arch/m68k/vectors.S \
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
	src/kernel/drivers/daynaport.c \
	src/kernel/drivers/radius.c \
	src/kernel/fs/vfs.c \
	src/kernel/fs/devfs.c \
	src/kernel/fs/crispfs.c \
	src/kernel/fs/fat.c \
	src/kernel/net/net.c \
	src/kernel/net/sock.c

LWIP_C_SRCS := \
	src/kernel/net/lwip/core/init.c \
	src/kernel/net/lwip/core/def.c \
	src/kernel/net/lwip/core/dns.c \
	src/kernel/net/lwip/core/inet_chksum.c \
	src/kernel/net/lwip/core/ip.c \
	src/kernel/net/lwip/core/mem.c \
	src/kernel/net/lwip/core/memp.c \
	src/kernel/net/lwip/core/netif.c \
	src/kernel/net/lwip/core/pbuf.c \
	src/kernel/net/lwip/core/raw.c \
	src/kernel/net/lwip/core/stats.c \
	src/kernel/net/lwip/core/sys.c \
	src/kernel/net/lwip/core/tcp.c \
	src/kernel/net/lwip/core/tcp_in.c \
	src/kernel/net/lwip/core/tcp_out.c \
	src/kernel/net/lwip/core/timeouts.c \
	src/kernel/net/lwip/core/udp.c \
	src/kernel/net/lwip/core/ethernet.c \
	src/kernel/net/lwip/core/ipv4/dhcp.c \
	src/kernel/net/lwip/core/ipv4/etharp.c \
	src/kernel/net/lwip/core/ipv4/icmp.c \
	src/kernel/net/lwip/core/ipv4/ip4.c \
	src/kernel/net/lwip/core/ipv4/ip4_addr.c \
	src/kernel/net/lwip/core/ipv4/ip4_frag.c

KERNEL_OBJS := \
	$(patsubst %.S,$(OBJROOT)/%.o,$(KERNEL_ASM_SRCS)) \
	$(patsubst %.c,$(OBJROOT)/%.o,$(KERNEL_C_SRCS)) \
	$(patsubst %.c,$(OBJROOT)/%.o,$(LWIP_C_SRCS))

LWIP_CFLAGS := $(CFLAGS) -Wno-error -Wno-unused-parameter -Wno-sign-compare \
               -Wno-unused-function -Wno-address-of-packed-member

# Auto-discover every app folder in src/apps/<name>/ containing main.c
APP_SRCS    := $(wildcard src/apps/*/main.c)
APP_NAMES   := $(patsubst src/apps/%/main.c,%,$(APP_SRCS))
APP_TARGETS := $(addprefix $(OBJROOT)/bin/,$(APP_NAMES))
HELP_DOCS   := $(wildcard docs/help/*.md) $(wildcard src/apps/*/help.md)

LIBGCC   := $(shell $(CC) -m$(CPU) -print-libgcc-file-name)
LIBCRISP := $(OBJROOT)/libcrisp.a

.PHONY: all build-arch clean distclean check-toolchain size disasm

# Default 'make' builds a single unified HD00_the_crisp_os.hda containing both
# 68000 and 68020/Radius kernels + apps (auto-selected by stage 2 at boot!).
all: check-toolchain
	@$(MAKE) CPU=68000 build-arch
	@$(MAKE) CPU=68020 build-arch
	@$(MAKE) $(DISK_DSK) $(DISK_HDA) $(HOME_HDA) size

build-arch: $(BOOT_BIN) $(SCSIDRVR_BIN) $(STAGE2_BIN) $(KERNEL_BIN) $(APP_TARGETS)

check-toolchain:
	@./scripts/setup-toolchain.sh --check "$(TOOLCHAIN)"

$(BUILD) $(OBJROOT):
	@mkdir -p $@

# ---- Bootloader (src/boot/, always 68000-safe for ROM handoff) ----

$(OBJROOT)/boot.o: src/boot/boot.S src/boot/layout.h | $(OBJROOT)
	$(CC) $(BOOT_ASFLAGS) -c $< -o $@

$(BOOT_BIN): $(OBJROOT)/boot.o
	$(LD) -Ttext=0x0000 --oformat=binary $< -o $@

$(OBJROOT)/scsidrvr.o: src/boot/scsidrvr.S | $(OBJROOT)
	$(CC) $(BOOT_ASFLAGS) -c $< -o $@

$(SCSIDRVR_BIN): $(OBJROOT)/scsidrvr.o
	$(LD) -Ttext=0x0000 --oformat=binary $< -o $@

$(OBJROOT)/stage2.o: src/boot/stage2.S src/boot/layout.h | $(OBJROOT)
	$(CC) $(BOOT_ASFLAGS) -c $< -o $@

$(STAGE2_BIN): $(OBJROOT)/stage2.o
	$(LD) -Ttext=0x3C0000 --oformat=binary $< -o $@

# ---- the crisp kernel (src/kernel/) ----

$(OBJROOT)/%.o: %.S | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(OBJROOT)/src/kernel/net/lwip/%.o: src/kernel/net/lwip/%.c | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(LWIP_CFLAGS) -c $< -o $@

$(OBJROOT)/%.o: %.c | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(KERNEL_ELF): $(KERNEL_OBJS) src/kernel/kernel.ld
	$(LD) --no-warn-rwx-segments -T src/kernel/kernel.ld -Map=$(OBJROOT)/the_crisp.map \
		$(KERNEL_OBJS) $(LIBGCC) -o $@

$(KERNEL_BIN): $(KERNEL_ELF)
	$(OBJCOPY) -O binary $< $@

# ---- the crisp shared API & POSIX library (src/api/) ----

APP_CFLAGS := -m$(CPU) -O2 -ffreestanding -fno-builtin -fno-stack-protector \
              -fno-store-merging -fomit-frame-pointer -ffunction-sections -fdata-sections \
              -Wall -Wextra -Werror \
              -Isrc/api/include -Isrc/api -Isrc/kernel/include

$(OBJROOT)/src/api/crt0.o: src/api/crt0.S | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(OBJROOT)/src/api/asm_mem.o: src/api/asm_mem.S | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(OBJROOT)/src/api/asm_str.o: src/api/asm_str.S | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(OBJROOT)/src/api/posix_libc.o: src/api/posix_libc.c | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(OBJROOT)/src/api/net_libc.o: src/api/net_libc.c | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(OBJROOT)/src/api/tui.o: src/api/tui.c src/api/include/crisp_tui.h | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(LIBCRISP): $(OBJROOT)/src/api/posix_libc.o $(OBJROOT)/src/api/net_libc.o $(OBJROOT)/src/api/tui.o $(OBJROOT)/src/api/asm_mem.o $(OBJROOT)/src/api/asm_str.o
	$(AR) rcs $@ $^

# ---- Standalone OS apps (src/apps/<name>/) ----

$(OBJROOT)/bin/%: src/apps/%/main.c $(OBJROOT)/src/api/crt0.o $(LIBCRISP) src/api/app.ld scripts/elf2crisp.py
	@mkdir -p $(OBJROOT)/bin $(OBJROOT)/src/apps/$*
	$(CC) $(APP_CFLAGS) -c $< -o $(OBJROOT)/src/apps/$*/main.o
	$(LD) -q --gc-sections --no-warn-rwx-segments -T src/api/app.ld \
		$(OBJROOT)/src/api/crt0.o $(OBJROOT)/src/apps/$*/main.o $(LIBCRISP) $(LIBGCC) \
		-o $(OBJROOT)/src/apps/$*/$*.elf
	python3 scripts/elf2crisp.py $(OBJROOT)/src/apps/$*/$*.elf $@

# ---- Unified Disk Images (68000 + 68020/Radius in one HD00_the_crisp_os.hda) ----

ROOTFS_IMG := $(BUILD)/rootfs.crispfs

$(ROOTFS_IMG): scripts/mkcrispfs.py $(HELP_DOCS) \
               $(patsubst %,$(BUILD)/obj_68000/bin/%,$(APP_NAMES)) \
               $(patsubst %,$(BUILD)/obj_68020/bin/%,$(APP_NAMES)) \
               $(BUILD)/obj_68000/the_crisp.bin $(BUILD)/obj_68020/the_crisp.bin | $(BUILD)
	python3 scripts/mkcrispfs.py \
		--out $(ROOTFS_IMG) \
		--blocks 8192 \
		--bin-dir $(BUILD)/obj_68000/bin \
		--bin020-dir $(BUILD)/obj_68020/bin \
		--help-dir docs/help \
		--apps-dir src/apps

$(DISK_DSK) $(DISK_HDA): $(BUILD)/obj_68000/boot.bin $(BUILD)/obj_68000/scsidrvr.bin $(BUILD)/obj_68000/stage2.bin \
                         $(BUILD)/obj_68000/the_crisp.bin $(BUILD)/obj_68020/the_crisp.bin $(ROOTFS_IMG) scripts/mkimage.py
	python3 scripts/mkimage.py \
		--boot $(BUILD)/obj_68000/boot.bin \
		--scsidrvr $(BUILD)/obj_68000/scsidrvr.bin \
		--stage2 $(BUILD)/obj_68000/stage2.bin \
		--kernel $(BUILD)/obj_68000/the_crisp.bin \
		--kernel020 $(BUILD)/obj_68020/the_crisp.bin \
		--rootfs $(ROOTFS_IMG) \
		--dsk $(DISK_DSK) \
		--hda $(DISK_HDA)

# Dedicated home disk: created ONLY if missing so OS rebuilds never wipe user data!
$(HOME_HDA): scripts/mkcrispfs.py | $(BUILD)
	@if [ ! -f "$(HOME_HDA)" ]; then \
		python3 scripts/mkcrispfs.py --out "$(HOME_HDA)" --blocks 16384 --inodes 1024 --empty; \
	fi

size: $(BUILD)/obj_68000/the_crisp.elf $(BUILD)/obj_68020/the_crisp.elf
	@echo "--- [the crisp unified image] ---"
	@$(SIZE) $(BUILD)/obj_68000/the_crisp.elf $(BUILD)/obj_68020/the_crisp.elf
	@ls -lh $(DISK_DSK) $(DISK_HDA) $(HOME_HDA)

disasm: $(KERNEL_ELF)
	$(OBJDUMP) -d -S $(KERNEL_ELF) | less

# clean rebuilds the OS while preserving HD20_the_crisp_home.hda!
clean:
	rm -rf $(BUILD)/obj_68000 $(BUILD)/obj_68020 $(BUILD)/src $(BUILD)/bin \
		$(BUILD)/*.o $(BUILD)/*.bin $(BUILD)/*.elf $(BUILD)/*.map \
		$(BUILD)/rootfs.crispfs $(BUILD)/the_crisp_os*.dsk $(BUILD)/HD00_the_crisp_os*.hda

# distclean removes everything including HD20_the_crisp_home.hda
distclean:
	rm -rf $(BUILD)
