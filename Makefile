# the crisp OS — top-level Makefile
#
# Directory layout:
#   scripts/          Host build scripts (toolchain, image & binary builders)
#   docs/help/        help-thingy pages for shell builtins
#   src/boot/         Mac ROM bootloader
#   src/kernel/       the crisp kernel
#   src/api/          Shared OS API & POSIX C library (libcrisp.a)
#   src/apps/<name>/  Standalone OS apps (main.c + help.md, auto-discovered)
#   ports/<name>/     Third-party ports (upstream submodule + port.mk + help.md)

TOOLCHAIN ?= $(HOME)/build/m68k-gcc-toolchain
CROSS     := $(TOOLCHAIN)/bin/m68k-elf-

CC      := $(CROSS)gcc
AS      := $(CROSS)as
AR      := $(CROSS)ar
LD      := $(CROSS)ld
OBJCOPY := $(CROSS)objcopy
OBJDUMP := $(CROSS)objdump
SIZE    := $(CROSS)size
STRIP   := $(CROSS)strip

CPU     ?= 68000
DEBUG   ?= 0
BUILD   := build

# Release objects stay in build/obj_*; debug objects live in build/debug/
# so `make debug` never rewrites HD60_the_crisp_os.hda.
ifeq ($(DEBUG),1)
  VARIANT_DIR := $(BUILD)/debug
  OPT_FLAGS   := -Og -g -DCRISP_DEBUG=1
  FRAME_FLAGS := -fno-omit-frame-pointer
  HDA_NAME    := HD60_the_crisp_os_DEBUG.hda
  DSK_NAME    := the_crisp_os_DEBUG.dsk
  APPS_HDA    := $(BUILD)/HD50_the_crisp_apps_DEBUG.hda
else
  VARIANT_DIR := $(BUILD)
  OPT_FLAGS   := -O2 -DNDEBUG
  FRAME_FLAGS := -fomit-frame-pointer
  APPS_HDA    := $(BUILD)/HD50_the_crisp_apps.hda
  ifeq ($(CPU),68020)
    HDA_NAME := HD60_the_crisp_os_020.hda
    DSK_NAME := the_crisp_os_020.dsk
  else
    HDA_NAME := HD60_the_crisp_os.hda
    DSK_NAME := the_crisp_os.dsk
  endif
endif

OBJROOT := $(VARIANT_DIR)/obj_$(CPU)
GEN_DIR := $(VARIANT_DIR)/gen

ifeq ($(DEBUG),1)
  KERNEL_OPT := $(OPT_FLAGS)
else
  KERNEL_OPT := -Os -DNDEBUG
endif

CFLAGS  := -m$(CPU) $(KERNEL_OPT) -ffreestanding -fno-builtin -fno-stack-protector \
           -fno-store-merging $(FRAME_FLAGS) -ffunction-sections -fdata-sections \
           --param=min-pagesize=0 \
           -Wall -Wextra -Werror -Isrc/kernel/include -I$(GEN_DIR) \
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
HOME_HDA     := $(BUILD)/HD40_the_crisp_home.hda
WIKI_HDA     := $(BUILD)/HD30_nugwiki.hda
# Volume names stored in the images and shown by Disk Utility.
ROOT_LABEL   ?= crisp OS
APPS_LABEL   ?= crisp Apps
HOME_LABEL   ?= crisp Home
WIKI_DUMP    := ports/nugwiki/dumps/simplewiki-latest-pages-articles.xml.bz2
WIKI_DATA    := ports/nugwiki/data
ROOTFS_IMG   := $(VARIANT_DIR)/rootfs.crispfs

KERNEL_ASM_SRCS := \
	src/kernel/arch/m68k/crt0.S \
	src/kernel/arch/m68k/vectors.S \
	src/kernel/arch/m68k/asm_fb.S \
	src/kernel/arch/m68k/asm_cursor.S \
	src/kernel/arch/m68k/asm_net.S \
	src/kernel/lib/asm_string.S \
	src/kernel/drivers/floppy_iwm.S

KERNEL_C_SRCS := \
	src/kernel/main.c \
	src/kernel/kprintf.c \
	src/kernel/lib/kstring.c \
	src/kernel/lib/inflate.c \
	src/kernel/lib/rand.c \
	src/kernel/mm/kalloc.c \
	src/kernel/proc/proc.c \
	src/kernel/proc/env.c \
	src/kernel/proc/fd.c \
	src/kernel/proc/pty.c \
	src/kernel/proc/syscall.c \
	src/kernel/api/dispatch.c \
	src/kernel/api/rom.c \
	src/kernel/api/font.c \
	src/kernel/api/gfx.c \
	src/kernel/api/richtext.c \
	src/kernel/api/widget.c \
	src/kernel/api/widget2.c \
	src/kernel/api/clip.c \
	src/kernel/api/ui.c \
	src/kernel/api/ipc.c \
	src/kernel/drivers/fb_console.c \
	src/kernel/drivers/via.c \
	src/kernel/drivers/scc.c \
	src/kernel/drivers/kbd.c \
	src/kernel/drivers/mouse.c \
	src/kernel/drivers/cursor.c \
	src/kernel/drivers/sound.c \
	src/kernel/drivers/scsi.c \
	src/kernel/drivers/floppy.c \
	src/kernel/drivers/daynaport.c \
	src/kernel/drivers/radius.c \
	src/kernel/fs/vfs.c \
	src/kernel/fs/devfs.c \
	src/kernel/fs/crispfs.c \
	src/kernel/fs/fat.c \
	src/kernel/fs/hfs.c \
	src/kernel/fs/hfsplus.c \
	src/kernel/fs/disk.c \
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
	$(patsubst %.c,$(OBJROOT)/%.o,$(LWIP_C_SRCS)) \
	$(OBJROOT)/gen/gen_cursors.o \
	$(OBJROOT)/gen/gen_patterns.o \
	$(OBJROOT)/gen/gen_icons.o

LWIP_CFLAGS := $(CFLAGS) -Wno-error -Wno-unused-parameter -Wno-sign-compare \
               -Wno-unused-function -Wno-address-of-packed-member

# Auto-discover Base OS binaries (src/bin/<name>/ -> HD00:/bin)
BASE_SRCS   := $(wildcard src/bin/*/main.c)
BASE_NAMES  := $(patsubst src/bin/%/main.c,%,$(BASE_SRCS))
# bench is a console tool (it only includes crisp_gui.h for its --ui microbenchmark),
# so keep it out of the GUI app catalog/launcher/dock.
GUI_BASE    := $(filter-out bench,$(patsubst src/bin/%/main.c,%,$(shell grep -l 'crisp_gui.h' $(BASE_SRCS))))
BASE_TARGETS := $(addprefix $(OBJROOT)/bin/,$(BASE_NAMES))

# Auto-discover Optional/Apps binaries (src/apps/<name>/ + ports/<name>/ -> HD10:/apps/bin)
# SSH is optional. Default apps image includes it; omit with: make WITH_SSH=0
WITH_SSH    ?= 1
APP_SRCS    := $(wildcard src/apps/*/main.c)
APP_NAMES   := $(patsubst src/apps/%/main.c,%,$(APP_SRCS))
ifeq ($(WITH_SSH),0)
APP_NAMES   := $(filter-out crisp-ssh,$(APP_NAMES))
endif
ifeq ($(wildcard ports/nugsurf/src/html.c),)
APP_NAMES   := $(filter-out crisp-browser,$(APP_NAMES))
endif
ifeq ($(wildcard ports/nugwiki/src/wiki.c),)
APP_NAMES   := $(filter-out crisp-wiki,$(APP_NAMES))
endif
ifeq ($(wildcard ports/nugbook/src/epub.c),)
APP_NAMES   := $(filter-out crisp-book,$(APP_NAMES))
endif
GUI_APPS    := $(patsubst src/apps/%/main.c,%,$(shell grep -l 'crisp_gui.h' $(APP_SRCS)))
PORT_MKS    := $(wildcard ports/*/port.mk)
PORT_CANDIDATES := $(patsubst ports/%/port.mk,%,$(PORT_MKS))
# Ports are optional: skip a port when its upstream submodule is not checked out.
PORT_NAMES  := $(foreach p,$(PORT_CANDIDATES),$(if $(wildcard ports/$(p)/upstream/*),$(p)))
MISSING_PORTS := $(filter-out $(PORT_NAMES),$(PORT_CANDIDATES))
APPS_DISK_NAMES := $(APP_NAMES) $(PORT_NAMES)
APPS_TARGETS := $(addprefix $(OBJROOT)/apps_bin/,$(APPS_DISK_NAMES))
BASE_HELP_DOCS := $(wildcard docs/help/*.md) $(wildcard src/bin/*/help.md)
APPS_HELP_DOCS := $(wildcard src/apps/*/help.md) $(wildcard ports/*/help.md)
FONT_SRCS   := $(wildcard assets/fonts/*.bdf) $(wildcard assets/fonts/*.hex)
FONTS_DIR   := $(VARIANT_DIR)/fonts
CURSOR_SRCS := $(wildcard assets/cursors/*.png assets/cursors/manifest.json)
PAT_SRCS    := $(wildcard assets/patterns/*.png assets/patterns/manifest.json)
ICON_SRCS   := $(wildcard assets/icons/*.png)
MINESWEEPER_TILE_PNGS := $(wildcard src/apps/crisp-minesweeper/tiles/*.png)
GEN_HEADERS := $(GEN_DIR)/gen_cursors.h $(GEN_DIR)/gen_patterns.h $(GEN_DIR)/gen_icons.h $(GEN_DIR)/crisp_ui_icons.h $(GEN_DIR)/crisp_minesweeper_tiles.h $(GEN_DIR)/crisp_picross_puzzles.h
UI_ICON_SRCS := $(wildcard assets/ui-icons/*.png)

LIBGCC   := $(shell $(CC) -m$(CPU) -print-libgcc-file-name)
LIBCRISP := $(OBJROOT)/libcrisp.a

.PHONY: all release debug os unified floppy apps apps-reset install-app stage-apps-sdk build-os-arch build-apps-arch \
	clean distclean check-toolchain size disasm emu smoke audit \
	nugwiki-data nugwiki-hda nugwiki-fixture-hda

# Default 'make' / 'make release' builds both Base OS (HD60) and persistent Apps (HD50).
all: release

release: os apps $(HOME_HDA) size

# Build only the lean Base OS (HD60_the_crisp_os.hda + 800K floppy). Never touches HD50/HD40.
os: check-toolchain
	@$(MAKE) DEBUG=0 CPU=68000 build-os-arch
	@$(MAKE) DEBUG=0 CPU=68020 build-os-arch
	@$(MAKE) DEBUG=0 $(BUILD)/the_crisp_os.dsk $(BUILD)/HD60_the_crisp_os.hda

# Build a self-contained single 800K bootable floppy (68000 kernel + RAM disk with desktop & core tools).
empty :=
space := $(empty) $(empty)
comma := ,
FLOPPY_APP_BINS := crisp-disk
ifneq ($(wildcard ports/nugsurf/src/html.c),)
FLOPPY_APP_BINS += crisp-browser
endif
FLOPPY_APP_CSV := $(subst $(space),$(comma),$(FLOPPY_APP_BINS))
FLOPPY_BINS := crisp-desktop,crisp-terminal,crisp-files,crisp-text-edit,crisp-settings,crisp-monitor,$(FLOPPY_APP_CSV),sh,edit,ls,cat,cp,mv,rm,mkdir,rmdir,touch,pwd,echo,clear,head,tail,grep,wc,stat,chmod,ln,ps,kill,free,df,uname,date,mount,umount,reboot,poweroff
FLOPPY_ROOTFS := $(BUILD)/floppy_rootfs.crispfs
FLOPPY_DSK := $(BUILD)/the_crisp_floppy.dsk

floppy: check-toolchain
	@$(MAKE) DEBUG=0 CPU=68000 build-os-arch $(patsubst %,$(BUILD)/obj_68000/apps_bin/%,$(FLOPPY_APP_BINS))
	@$(MAKE) DEBUG=0 $(FLOPPY_DSK)

$(FLOPPY_ROOTFS): scripts/mkcrispfs.py \
                  $(patsubst %,$(BUILD)/obj_68000/bin/%,$(BASE_NAMES)) \
                  $(patsubst %,$(BUILD)/obj_68000/apps_bin/%,$(FLOPPY_APP_BINS)) | $(BUILD)
	python3 scripts/mkcrispfs.py \
		--out $(FLOPPY_ROOTFS) \
		--label "$(ROOT_LABEL)" \
		--blocks 2048 \
		--inodes 128 \
		--bin-dir $(BUILD)/obj_68000/bin \
		--bin-dir $(BUILD)/obj_68000/apps_bin \
		--include-bins "$(FLOPPY_BINS)" \
		--no-ota \
		--seed-home crisp

$(FLOPPY_DSK): $(BUILD)/obj_68000/boot.bin $(BUILD)/obj_68000/stage2.bin \
               $(BUILD)/obj_68000/the_crisp.bin $(FLOPPY_ROOTFS) scripts/mkimage.py
	python3 scripts/mkimage.py \
		--boot $(BUILD)/obj_68000/boot.bin \
		--stage2 $(BUILD)/obj_68000/stage2.bin \
		--kernel $(BUILD)/obj_68000/the_crisp.bin \
		--ramdisk $(FLOPPY_ROOTFS) \
		--compress-ramdisk \
		--dsk $(FLOPPY_DSK)

# Build only changed apps/ports + TCC SDK and incrementally upsert into persistent HD50.
# Never rebuilds the kernel or touches HD60!
apps: check-toolchain
	@$(MAKE) DEBUG=0 CPU=68000 build-apps-arch
	@$(MAKE) DEBUG=0 CPU=68020 build-apps-arch
	@$(MAKE) DEBUG=0 install-apps-disk

# Format a fresh persistent HD50_the_crisp_apps.hda and install all apps + SDK.
apps-reset:
	rm -f $(BUILD)/HD50_the_crisp_apps.hda
	@$(MAKE) apps

# Build and incrementally upsert a single app (e.g. make install-app APP=crisp-book).
install-app: check-toolchain
	@test -n "$(APP)" || { echo "Usage: make install-app APP=<name>"; exit 1; }
	@$(MAKE) DEBUG=0 CPU=68000 $(BUILD)/obj_68000/apps_bin/$(APP)
	@$(MAKE) DEBUG=0 CPU=68020 $(BUILD)/obj_68020/apps_bin/$(APP)
	@help_arg=""; \
	if [ -f "src/apps/$(APP)/help.md" ]; then help_arg="--put src/apps/$(APP)/help.md:/etc/help/$(APP).md"; \
	elif [ -f "ports/$(APP)/help.md" ]; then help_arg="--put ports/$(APP)/help.md:/etc/help/$(APP).md"; fi; \
	python3 scripts/crisp-install.py --hda $(BUILD)/HD50_the_crisp_apps.hda --label "$(APPS_LABEL)" \
		--put $(BUILD)/obj_68000/apps_bin/$(APP):/bin/$(APP) \
		--put $(BUILD)/obj_68020/apps_bin/$(APP):/bin020/$(APP) \
		$$help_arg \
		$(if $(filter crisp-ssh,$(APP)),$(addprefix --delete ,$(foreach n,$(SSH_LINK_NAMES),/bin/$(n) /bin020/$(n))) $(addprefix --symlink ,$(SSH_SYMLINKS)))

# Debug image for Snow: unstripped, -Og -g, CRISP_DEBUG. Does not touch release HD60/HD50.
debug: check-toolchain
	@$(MAKE) DEBUG=1 CPU=68000 build-os-arch build-apps-arch
	@$(MAKE) DEBUG=1 CPU=68020 build-os-arch build-apps-arch
	@$(MAKE) DEBUG=1 $(BUILD)/the_crisp_os_DEBUG.dsk $(BUILD)/HD60_the_crisp_os_DEBUG.hda $(HOME_HDA) install-apps-disk size

build-os-arch: $(BOOT_BIN) $(SCSIDRVR_BIN) $(STAGE2_BIN) $(KERNEL_BIN) $(BASE_TARGETS)

build-apps-arch: $(OBJROOT)/src/api/crt0.o $(LIBCRISP) $(GEN_HEADERS) $(APPS_TARGETS)
	@$(foreach p,$(MISSING_PORTS),echo "skipping port $(p): git submodule update --init ports/$(p)/upstream";)


check-toolchain:
	@./scripts/setup-toolchain.sh --check "$(TOOLCHAIN)"

$(sort $(BUILD) $(VARIANT_DIR) $(OBJROOT)):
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

# ---- Generated PNG assets (assets/cursors, assets/patterns, assets/icons) ----

$(GEN_DIR)/gen_cursors.h $(GEN_DIR)/gen_cursors.c: scripts/png2crisp.py $(CURSOR_SRCS) | $(VARIANT_DIR)
	python3 scripts/png2crisp.py cursors --src-dir assets/cursors --out-dir $(GEN_DIR) --format c

$(GEN_DIR)/gen_patterns.h $(GEN_DIR)/gen_patterns.c: scripts/png2crisp.py $(PAT_SRCS) | $(VARIANT_DIR)
	python3 scripts/png2crisp.py patterns --src-dir assets/patterns --out-dir $(GEN_DIR) --format c

$(GEN_DIR)/gen_icons.h $(GEN_DIR)/gen_icons.c: scripts/png2crisp.py $(ICON_SRCS) | $(VARIANT_DIR)
	python3 scripts/png2crisp.py icons --src-dir assets/icons --out-dir $(GEN_DIR) --format c

$(GEN_DIR)/crisp_ui_icons.h: scripts/mkuiicons.py $(UI_ICON_SRCS) | $(VARIANT_DIR)
	python3 scripts/mkuiicons.py assets/ui-icons $@ CRISP_UI_ICONS_H

$(GEN_DIR)/crisp_minesweeper_tiles.h: src/apps/crisp-minesweeper/tools/gen_tiles.py $(MINESWEEPER_TILE_PNGS) | $(VARIANT_DIR)
	python3 src/apps/crisp-minesweeper/tools/gen_tiles.py $@

# Always re-run the picross puzzle converter before app builds; the script
# only rewrites the header when puzzles/world names changed, so additions,
# edits, and deletions are always reflected on the next build.
.PHONY: FORCE
FORCE:
$(GEN_DIR)/crisp_picross_puzzles.h: scripts/gen_picross_puzzles.py FORCE | $(VARIANT_DIR)
	@mkdir -p $(GEN_DIR)
	python3 scripts/gen_picross_puzzles.py src/apps/crisp-picross/puzzles $@

$(OBJROOT)/gen/gen_cursors.o: $(GEN_DIR)/gen_cursors.c $(GEN_DIR)/gen_cursors.h | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJROOT)/gen/gen_patterns.o: $(GEN_DIR)/gen_patterns.c $(GEN_DIR)/gen_patterns.h $(KERNEL_HEADERS) | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# ---- the crisp kernel (src/kernel/) ----

KERNEL_HEADERS := $(wildcard src/kernel/include/*.h) $(wildcard src/kernel/net/*.h) \
                  $(wildcard src/boot/*.h) $(GEN_HEADERS)

$(OBJROOT)/%.o: %.S $(KERNEL_HEADERS) | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(OBJROOT)/src/kernel/net/lwip/%.o: src/kernel/net/lwip/%.c $(KERNEL_HEADERS) | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(LWIP_CFLAGS) -c $< -o $@

$(OBJROOT)/src/kernel/lib/inflate.o: src/kernel/lib/inflate.c $(KERNEL_HEADERS) | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(if $(filter 1,$(DEBUG)),,-O2) -c $< -o $@

$(OBJROOT)/%.o: %.c $(KERNEL_HEADERS) | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(KERNEL_ELF): $(KERNEL_OBJS) src/kernel/kernel.ld
	$(LD) --no-warn-rwx-segments --gc-sections -T src/kernel/kernel.ld -Map=$(OBJROOT)/the_crisp.map \
		$(KERNEL_OBJS) $(LIBGCC) -o $@
ifneq ($(DEBUG),1)
	$(STRIP) --strip-unneeded $@
endif

$(KERNEL_BIN): $(KERNEL_ELF)
	$(OBJCOPY) -O binary $< $@

# ---- the crisp shared API & POSIX library (src/api/) ----

APP_CFLAGS := -m$(CPU) $(OPT_FLAGS) -ffreestanding -fno-builtin -fno-stack-protector \
              -fno-store-merging $(FRAME_FLAGS) -ffunction-sections -fdata-sections \
              -Wall -Wextra -Werror \
              -Isrc/api/include -Isrc/api -Isrc/kernel/include -I$(GEN_DIR)

$(OBJROOT)/src/api/crt0.o: src/api/crt0.S | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(OBJROOT)/src/api/asm_mem.o: src/api/asm_mem.S | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(OBJROOT)/src/api/asm_str.o: src/api/asm_str.S | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(OBJROOT)/src/api/asm_fast.o: src/api/asm_fast.S | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(OBJROOT)/src/api/asm_setjmp.o: src/api/asm_setjmp.S | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(OBJROOT)/src/api/posix_libc.o: src/api/posix_libc.c $(wildcard src/api/include/*.h) | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(OBJROOT)/src/api/net_libc.o: src/api/net_libc.c | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(OBJROOT)/src/api/netcfg_libc.o: src/api/netcfg_libc.c src/api/include/crisp_netcfg.h | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(OBJROOT)/src/api/tui.o: src/api/tui.c src/api/include/crisp_tui.h | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(OBJROOT)/src/api/gui_libc.o: src/api/gui_libc.c src/api/include/crisp_gui.h src/kernel/include/crisp_api.h | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(OBJROOT)/src/api/icon_libc.o: src/api/icon_libc.c src/api/include/crisp_gui.h src/kernel/include/crisp_api.h | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(OBJROOT)/src/api/disk_libc.o: src/api/disk_libc.c src/api/include/crisp_disk.h src/kernel/include/disk.h | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(OBJROOT)/src/api/posix_ext.o: src/api/posix_ext.c | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(OBJROOT)/src/api/xdg_libc.o: src/api/xdg_libc.c src/api/include/crisp_xdg.h | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(OBJROOT)/src/api/dialog_libc.o: src/api/dialog_libc.c src/api/include/crisp_gui.h src/api/include/crisp_config.h src/api/include/crisp_xdg.h src/api/include/crisp_disk.h src/api/crisp_user.h | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(OBJROOT)/src/api/settings_libc.o: src/api/settings_libc.c src/api/include/crisp_gui.h | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(OBJROOT)/src/api/desktop_libc.o: src/api/desktop_libc.c src/api/include/crisp_desktop.h src/api/include/crisp_disk.h $(GEN_DIR)/gen_icons.h | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) $(if $(filter 1,$(DEBUG)),,-Os) -c $< -o $@

$(OBJROOT)/gen/gen_icons.o: $(GEN_DIR)/gen_icons.c $(GEN_DIR)/gen_icons.h src/kernel/include/crisp_api.h | $(OBJROOT)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(LIBCRISP): $(OBJROOT)/src/api/posix_libc.o $(OBJROOT)/src/api/posix_ext.o $(OBJROOT)/src/api/disk_libc.o $(OBJROOT)/src/api/net_libc.o $(OBJROOT)/src/api/netcfg_libc.o $(OBJROOT)/src/api/tui.o $(OBJROOT)/src/api/gui_libc.o $(OBJROOT)/src/api/icon_libc.o $(OBJROOT)/src/api/xdg_libc.o $(OBJROOT)/src/api/dialog_libc.o $(OBJROOT)/src/api/settings_libc.o $(OBJROOT)/src/api/desktop_libc.o $(OBJROOT)/src/api/asm_mem.o $(OBJROOT)/src/api/asm_str.o $(OBJROOT)/src/api/asm_fast.o $(OBJROOT)/src/api/asm_setjmp.o
	$(AR) rcs $@ $^

# ---- Base OS binaries (src/bin/<name>/ -> HD00:/bin) ----

.SECONDEXPANSION:
$(OBJROOT)/bin/%: src/bin/%/main.c $$(wildcard src/bin/$$*/*.c) $$(wildcard src/bin/$$*/*.h) $(wildcard src/api/include/*.h) $(wildcard src/api/saver/*.c) $(GEN_HEADERS) $(OBJROOT)/src/api/crt0.o $(LIBCRISP) src/api/app.ld scripts/elf2crisp.py
	@mkdir -p $(OBJROOT)/bin $(OBJROOT)/src/bin/$*
	@set -e; \
	objs=""; \
	for s in src/bin/$*/*.c; do \
		o=$(OBJROOT)/src/bin/$*/$$(basename $$s .c).o; \
		$(CC) $(APP_CFLAGS) $(if $(filter crisp-desktop,$*),$(if $(filter 1,$(DEBUG)),,-Os)) -c $$s -o $$o; \
		objs="$$objs $$o"; \
	done; \
	if [ "$*" = "crisp-desktop" ] || [ "$*" = "crisp-settings" ]; then \
		mkdir -p $(OBJROOT)/src/api/saver; \
		for s in src/api/saver/*.c; do \
			o=$(OBJROOT)/src/api/saver/$$(basename $$s .c).o; \
			$(CC) $(APP_CFLAGS) $(if $(filter 1,$(DEBUG)),,-Os) -c $$s -o $$o; \
			objs="$$objs $$o"; \
		done; \
	fi; \
	if [ "$*" = "crisp-settings" ]; then \
		o=$(OBJROOT)/src/bin/crisp-settings/saver_host.o; \
		$(CC) $(APP_CFLAGS) $(if $(filter 1,$(DEBUG)),,-Os) -c src/bin/crisp-desktop/saver_host.c -o $$o; \
		objs="$$objs $$o"; \
	fi; \
	$(LD) -q --gc-sections --no-warn-rwx-segments -T src/api/app.ld \
		$(OBJROOT)/src/api/crt0.o $$objs $(LIBCRISP) $(LIBGCC) \
		-o $(OBJROOT)/src/bin/$*/$*.elf
ifneq ($(DEBUG),1)
	$(STRIP) --strip-unneeded $(OBJROOT)/src/bin/$*/$*.elf
endif
	python3 scripts/elf2crisp.py $(OBJROOT)/src/bin/$*/$*.elf $@ --flags $(if $(filter $*,$(GUI_BASE)),1,0) --stack $(if $(filter sh crisp-dbg crisp-ota crisp-settings crisp-files crisp-setup crisp-terminal crisp-text-edit crisp-monitor crisp-network net,$*),32768,16384)

# ---- Optional / Apps Disk binaries (src/apps/<name>/ -> HD10:/apps/bin) ----

CRISP_BOOK_CORE := \
	ports/nugbook/src/bookio.c \
	ports/nugbook/src/inflate.c \
	ports/nugbook/src/zipread.c \
	ports/nugbook/src/epub.c \
	ports/nugbook/src/layout.c \
	ports/nugbook/src/epubtrim.c

$(OBJROOT)/apps_bin/crisp-book: src/apps/crisp-book/main.c src/apps/crisp-book/help.md $(CRISP_BOOK_CORE) $(wildcard src/api/include/*.h) $(GEN_HEADERS) $(OBJROOT)/src/api/crt0.o $(LIBCRISP) src/api/app.ld scripts/elf2crisp.py
	@mkdir -p $(OBJROOT)/apps_bin $(OBJROOT)/src/apps/crisp-book $(OBJROOT)/ports/nugbook
	@set -e; \
	objs=""; \
	$(CC) $(APP_CFLAGS) -Iports/nugbook/src -c src/apps/crisp-book/main.c -o $(OBJROOT)/src/apps/crisp-book/main.o; \
	objs="$$objs $(OBJROOT)/src/apps/crisp-book/main.o"; \
	for s in $(CRISP_BOOK_CORE); do \
		o=$(OBJROOT)/ports/nugbook/$$(basename $$s .c).o; \
		$(CC) $(APP_CFLAGS) -O2 -fomit-frame-pointer -Wno-error -Iports/nugbook/src -c $$s -o $$o; \
		objs="$$objs $$o"; \
	done; \
	$(LD) -q --gc-sections --no-warn-rwx-segments -T src/api/app.ld \
		$(OBJROOT)/src/api/crt0.o $$objs $(LIBCRISP) $(LIBGCC) \
		-o $(OBJROOT)/src/apps/crisp-book/crisp-book.elf
ifneq ($(DEBUG),1)
	$(STRIP) --strip-unneeded $(OBJROOT)/src/apps/crisp-book/crisp-book.elf
endif
	python3 scripts/elf2crisp.py $(OBJROOT)/src/apps/crisp-book/crisp-book.elf $@ --flags 1 --stack 32768

NUGWIKI_CORE := \
	ports/nugwiki/src/wiki.c \
	ports/nugwiki/src/layout.c \
	ports/nugwiki/src/prefs.c \
	ports/nugwiki/src/bookmarks.c \
	ports/nugwiki/src/session.c
NUGWIKI_PATCHES := $(wildcard src/apps/crisp-wiki/patches/*.patch)

$(OBJROOT)/apps_bin/crisp-wiki: src/apps/crisp-wiki/main.c src/apps/crisp-wiki/help.md $(NUGWIKI_CORE) $(NUGWIKI_PATCHES) $(wildcard src/api/include/*.h) $(GEN_HEADERS) $(OBJROOT)/src/api/crt0.o $(LIBCRISP) src/api/app.ld scripts/elf2crisp.py
	@mkdir -p $(OBJROOT)/apps_bin $(OBJROOT)/src/apps/crisp-wiki $(OBJROOT)/ports/nugwiki
	@rm -rf $(OBJROOT)/ports/nugwiki/src
	@mkdir -p $(OBJROOT)/ports/nugwiki/src
	@cp -R ports/nugwiki/src/. $(OBJROOT)/ports/nugwiki/src/
	@for p in $(NUGWIKI_PATCHES); do \
		[ -f "$$p" ] || continue; \
		( cd $(OBJROOT)/ports/nugwiki/src && patch -p1 < "$(abspath $$p)" ); \
	done
	@set -e; \
	objs=""; \
	$(CC) $(APP_CFLAGS) -Iports/nugwiki/src -c src/apps/crisp-wiki/main.c -o $(OBJROOT)/src/apps/crisp-wiki/main.o; \
	objs="$$objs $(OBJROOT)/src/apps/crisp-wiki/main.o"; \
	for s in $(NUGWIKI_CORE); do \
		o=$(OBJROOT)/ports/nugwiki/$$(basename $$s .c).o; \
		src=$(OBJROOT)/ports/nugwiki/$${s#ports/nugwiki/}; \
		$(CC) $(APP_CFLAGS) -O2 -fomit-frame-pointer -Wno-error -Wno-unused-parameter -I$(OBJROOT)/ports/nugwiki/src -Iports/nugwiki/src -c $$src -o $$o; \
		objs="$$objs $$o"; \
	done; \
	$(LD) -q --gc-sections --no-warn-rwx-segments -T src/api/app.ld \
		$(OBJROOT)/src/api/crt0.o $$objs $(LIBCRISP) $(LIBGCC) \
		-o $(OBJROOT)/src/apps/crisp-wiki/crisp-wiki.elf
ifneq ($(DEBUG),1)
	$(STRIP) --strip-unneeded $(OBJROOT)/src/apps/crisp-wiki/crisp-wiki.elf
endif
	python3 scripts/elf2crisp.py $(OBJROOT)/src/apps/crisp-wiki/crisp-wiki.elf $@ --flags 1 --stack 32768

nugwiki-data:
	@test -f ports/nugwiki/scripts/setup-data.sh || { echo "ports/nugwiki submodule missing"; exit 1; }
	cd ports/nugwiki && ./scripts/setup-data.sh $(if $(SRC),"$(SRC)",)

nugwiki-hda: nugwiki-data
	cd ports/nugwiki && HD30="$(abspath $(WIKI_HDA))" ./scripts/install-to-hda.sh data "$(abspath $(WIKI_HDA))"

nugwiki-fixture-hda:
	@mkdir -p $(BUILD) /tmp/nugwiki_fixture
	rm -rf /tmp/nugwiki_fixture
	python3 ports/nugwiki/pack.py ports/nugwiki/tests/fixture.xml /tmp/nugwiki_fixture --stats
	cd ports/nugwiki && ./scripts/install-to-hda.sh /tmp/nugwiki_fixture "$(abspath $(WIKI_HDA))"

CRISP_BROWSER_C_CORE := \
	ports/nugsurf/src/html.c \
	ports/nugsurf/src/http.c \
	ports/nugsurf/src/img.c \
	ports/nugsurf/src/picojpeg.c
CRISP_BROWSER_ASM_CORE := \
	ports/nugsurf/src/surf_asm.S

$(OBJROOT)/apps_bin/crisp-browser: $(wildcard src/apps/crisp-browser/*.c) $(wildcard src/apps/crisp-browser/*.h) $(wildcard src/apps/crisp-browser/compat/*.h) $(wildcard src/apps/crisp-browser/compat/sys/*.h) $(CRISP_BROWSER_C_CORE) $(CRISP_BROWSER_ASM_CORE) $(wildcard src/api/include/*.h) $(GEN_HEADERS) $(OBJROOT)/src/api/crt0.o $(LIBCRISP) src/api/app.ld scripts/elf2crisp.py
	@mkdir -p $(OBJROOT)/apps_bin $(OBJROOT)/src/apps/crisp-browser $(OBJROOT)/ports/nugsurf
	@set -e; \
	objs=""; \
	for s in src/apps/crisp-browser/*.c; do \
		o=$(OBJROOT)/src/apps/crisp-browser/$$(basename $$s .c).o; \
		$(CC) -Isrc/apps/crisp-browser/compat $(APP_CFLAGS) -Iports/nugsurf/src -c $$s -o $$o; \
		objs="$$objs $$o"; \
	done; \
	for s in $(CRISP_BROWSER_C_CORE); do \
		o=$(OBJROOT)/ports/nugsurf/$$(basename $$s .c).o; \
		$(CC) -Isrc/apps/crisp-browser/compat $(APP_CFLAGS) -Wno-error -Wno-unused-parameter -Wno-sign-compare -Wno-unused-function -Iports/nugsurf/src -c $$s -o $$o; \
		objs="$$objs $$o"; \
	done; \
	for s in $(CRISP_BROWSER_ASM_CORE); do \
		o=$(OBJROOT)/ports/nugsurf/$$(basename $$s .S).o; \
		$(CC) $(ASFLAGS) -c $$s -o $$o; \
		objs="$$objs $$o"; \
	done; \
	$(LD) -q --gc-sections --no-warn-rwx-segments -T src/api/app.ld \
		$(OBJROOT)/src/api/crt0.o $$objs $(LIBCRISP) $(LIBGCC) \
		-o $(OBJROOT)/src/apps/crisp-browser/crisp-browser.elf
ifneq ($(DEBUG),1)
	$(STRIP) --strip-unneeded $(OBJROOT)/src/apps/crisp-browser/crisp-browser.elf
endif
	python3 scripts/elf2crisp.py $(OBJROOT)/src/apps/crisp-browser/crisp-browser.elf $@ --flags 1 --stack 32768

$(OBJROOT)/apps_bin/crisp-ssh: $(wildcard src/apps/crisp-ssh/*.c) $(wildcard src/apps/crisp-ssh/*.h) $(wildcard src/api/include/*.h) $(GEN_HEADERS) $(OBJROOT)/src/api/crt0.o $(LIBCRISP) src/api/app.ld scripts/elf2crisp.py
	@mkdir -p $(OBJROOT)/apps_bin $(OBJROOT)/src/apps/crisp-ssh
	@set -e; \
	objs=""; \
	for s in src/apps/crisp-ssh/*.c; do \
		o=$(OBJROOT)/src/apps/crisp-ssh/$$(basename $$s .c).o; \
		$(CC) $(APP_CFLAGS) -Wno-error -c $$s -o $$o; \
		objs="$$objs $$o"; \
	done; \
	$(LD) -q --gc-sections --no-warn-rwx-segments -T src/api/app.ld \
		$(OBJROOT)/src/api/crt0.o $$objs $(LIBCRISP) $(LIBGCC) \
		-o $(OBJROOT)/src/apps/crisp-ssh/crisp-ssh.elf
ifneq ($(DEBUG),1)
	$(STRIP) --strip-unneeded $(OBJROOT)/src/apps/crisp-ssh/crisp-ssh.elf
endif
	python3 scripts/elf2crisp.py $(OBJROOT)/src/apps/crisp-ssh/crisp-ssh.elf $@ --flags 0 --stack 32768

$(OBJROOT)/apps_bin/%: src/apps/%/main.c $$(wildcard src/apps/$$*/*.c) $$(wildcard src/apps/$$*/*.h) $(wildcard src/api/include/*.h) $(GEN_HEADERS) $(OBJROOT)/src/api/crt0.o $(LIBCRISP) src/api/app.ld scripts/elf2crisp.py
	@mkdir -p $(OBJROOT)/apps_bin $(OBJROOT)/src/apps/$*
	@set -e; \
	objs=""; \
	for s in src/apps/$*/*.c; do \
		o=$(OBJROOT)/src/apps/$*/$$(basename $$s .c).o; \
		$(CC) $(APP_CFLAGS) -c $$s -o $$o; \
		objs="$$objs $$o"; \
	done; \
	$(LD) -q --gc-sections --no-warn-rwx-segments -T src/api/app.ld \
		$(OBJROOT)/src/api/crt0.o $$objs $(LIBCRISP) $(LIBGCC) \
		-o $(OBJROOT)/src/apps/$*/$*.elf
ifneq ($(DEBUG),1)
	$(STRIP) --strip-unneeded $(OBJROOT)/src/apps/$*/$*.elf
endif
	python3 scripts/elf2crisp.py $(OBJROOT)/src/apps/$*/$*.elf $@ --flags $(if $(filter $*,$(GUI_APPS)),1,0) --stack $(if $(filter crisp-share crisp-disk make,$*),32768,16384)

# ---- Third-party ports (ports/<name>/ -> HD10:/apps/bin) ----

TCC_EXTRA_SRCS := \
	ports/tcc/config.h \
	ports/tcc/tccdefs_.h \
	ports/tcc/m68k-gen.c \
	ports/tcc/m68k-link.c \
	ports/tcc/crisp_crx1.c

$(OBJROOT)/apps_bin/tcc: ports/tcc/port.mk ports/tcc/help.md $(TCC_EXTRA_SRCS) $(wildcard ports/tcc/patches/*.patch) $(OBJROOT)/src/api/crt0.o $(LIBCRISP) src/api/app.ld scripts/elf2crisp.py
	@if [ ! -d ports/tcc/upstream ] || [ -z "$$(ls -A ports/tcc/upstream 2>/dev/null)" ]; then \
		echo "port tcc: upstream submodule missing (git submodule update --init ports/tcc/upstream)"; \
		exit 1; \
	fi
	@mkdir -p $(OBJROOT)/apps_bin $(OBJROOT)/ports/tcc/src
	@rm -rf $(OBJROOT)/ports/tcc/src/*
	@cp ports/tcc/upstream/*.c ports/tcc/upstream/*.h ports/tcc/upstream/*.def $(OBJROOT)/ports/tcc/src/
	@if [ -d ports/tcc/patches ]; then \
		for p in ports/tcc/patches/*.patch; do \
			[ -f "$$p" ] || continue; \
			( cd $(OBJROOT)/ports/tcc/src && patch -p1 < "$(abspath $$p)" ); \
		done; \
	fi
	@cp $(TCC_EXTRA_SRCS) $(OBJROOT)/ports/tcc/src/
	$(CC) $(APP_CFLAGS) -Wno-error -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable \
		-Wno-sign-compare -Wno-implicit-fallthrough -Wno-pointer-sign \
		-DONE_SOURCE=1 -D__CRISP__=1 -I$(OBJROOT)/ports/tcc/src \
		-c $(OBJROOT)/ports/tcc/src/tcc.c -o $(OBJROOT)/ports/tcc/tcc.o
	$(LD) -q --gc-sections --no-warn-rwx-segments -T src/api/app.ld \
		$(OBJROOT)/src/api/crt0.o $(OBJROOT)/ports/tcc/tcc.o $(LIBCRISP) $(LIBGCC) \
		-o $(OBJROOT)/ports/tcc/tcc.elf
ifneq ($(DEBUG),1)
	$(STRIP) --strip-unneeded $(OBJROOT)/ports/tcc/tcc.elf
endif
	python3 scripts/elf2crisp.py $(OBJROOT)/ports/tcc/tcc.elf $@ --flags 0 --stack 65536

$(OBJROOT)/apps_bin/%: ports/%/port.mk ports/%/help.md $(OBJROOT)/src/api/crt0.o $(LIBCRISP) src/api/app.ld scripts/elf2crisp.py
	@if [ ! -d ports/$*/upstream ] || [ -z "$$(ls -A ports/$*/upstream 2>/dev/null)" ]; then \
		echo "port $*: upstream submodule missing (git submodule update --init ports/$*/upstream)"; \
		exit 1; \
	fi
	@mkdir -p $(OBJROOT)/apps_bin $(OBJROOT)/ports/$*
	@rm -rf $(OBJROOT)/ports/$*/src
	@mkdir -p $(OBJROOT)/ports/$*/src
	@cp -R ports/$*/upstream/. $(OBJROOT)/ports/$*/src/
	@if [ -d ports/$*/patches ]; then \
		for p in ports/$*/patches/*.patch; do \
			[ -f "$$p" ] || continue; \
			( cd $(OBJROOT)/ports/$*/src && patch -p1 < "$(abspath $$p)" ); \
		done; \
	fi
	@set -e; \
	objs=""; \
	srcs=$$(awk -F= '/^SRCS[[:space:]]*=/{sub(/^[^=]*=[[:space:]]*/,""); print}' ports/$*/port.mk); \
	for s in $$srcs; do \
		base=$$(basename $$s .c); \
		$(CC) $(APP_CFLAGS) -Wno-error -Wno-unused-parameter -Wno-sign-compare -Iports/$* -I$(OBJROOT)/ports/$*/src -c $(OBJROOT)/ports/$*/src/$$(basename $$s) -o $(OBJROOT)/ports/$*/$$base.o; \
		objs="$$objs $(OBJROOT)/ports/$*/$$base.o"; \
	done; \
	$(LD) -q --gc-sections --no-warn-rwx-segments -T src/api/app.ld \
		$(OBJROOT)/src/api/crt0.o $$objs $(LIBCRISP) $(LIBGCC) \
		-o $(OBJROOT)/ports/$*/$*.elf
	python3 scripts/elf2crisp.py $(OBJROOT)/ports/$*/$*.elf $@ --flags 0 --stack 32768

# ---- Unified Base OS Disk Images (HD00: 4 MB rootfs, 68000 + 68020) ----

$(FONTS_DIR)/.stamp: scripts/mkcfnt.py $(FONT_SRCS) | $(VARIANT_DIR)
	@rm -rf $(FONTS_DIR)
	python3 scripts/mkcfnt.py --src-dir assets/fonts --out-dir $(FONTS_DIR)
	@touch $@

$(ROOTFS_IMG): scripts/mkcrispfs.py $(BASE_HELP_DOCS) $(FONTS_DIR)/.stamp \
               $(patsubst %,$(VARIANT_DIR)/obj_68000/bin/%,$(BASE_NAMES)) \
               $(patsubst %,$(VARIANT_DIR)/obj_68020/bin/%,$(BASE_NAMES)) \
               $(VARIANT_DIR)/obj_68000/the_crisp.bin $(VARIANT_DIR)/obj_68020/the_crisp.bin | $(VARIANT_DIR)
	@for d in $(VARIANT_DIR)/obj_68000/bin $(VARIANT_DIR)/obj_68020/bin; do \
		for f in $$d/*; do \
			[ -e "$$f" ] || continue; \
			keep=0; \
			for n in $(BASE_NAMES); do [ "$$(basename $$f)" = "$$n" ] && keep=1; done; \
			[ $$keep -eq 1 ] || rm -f "$$f"; \
		done; \
	done
	python3 scripts/mkcrispfs.py \
		--out $(ROOTFS_IMG) \
		--label "$(ROOT_LABEL)" \
		--blocks 8192 \
		--inodes 512 \
		--bin-dir $(VARIANT_DIR)/obj_68000/bin \
		--bin020-dir $(VARIANT_DIR)/obj_68020/bin \
		--help-dir docs/help \
		--apps-dir src/bin \
		--fonts-dir $(FONTS_DIR)

$(DISK_DSK) $(DISK_HDA): $(VARIANT_DIR)/obj_68000/boot.bin $(VARIANT_DIR)/obj_68000/scsidrvr.bin $(VARIANT_DIR)/obj_68000/stage2.bin \
                         $(VARIANT_DIR)/obj_68000/the_crisp.bin $(VARIANT_DIR)/obj_68020/the_crisp.bin $(ROOTFS_IMG) scripts/mkimage.py
	python3 scripts/mkimage.py \
		--boot $(VARIANT_DIR)/obj_68000/boot.bin \
		--scsidrvr $(VARIANT_DIR)/obj_68000/scsidrvr.bin \
		--stage2 $(VARIANT_DIR)/obj_68000/stage2.bin \
		--kernel $(VARIANT_DIR)/obj_68000/the_crisp.bin \
		--kernel020 $(VARIANT_DIR)/obj_68020/the_crisp.bin \
		--rootfs $(ROOTFS_IMG) \
		--dsk $(DISK_DSK) \
		--hda $(DISK_HDA)

# ---- Persistent Apps & C SDK Disk (HD10: 8 MB, incrementally updated) ----

TCC_SDK_ROOT := $(VARIANT_DIR)/sdk_root
SSH_BIN_NAMES := crisp-ssh ssh sshd ssh-keygen
SSH_LINK_NAMES := ssh sshd ssh-keygen
SSH_DISK_PATHS := $(foreach n,$(SSH_BIN_NAMES),/bin/$(n) /bin020/$(n)) \
                  /etc/help/crisp-ssh.md /etc/settings/ssh.conf
SSH_SYMLINKS := $(foreach n,$(SSH_LINK_NAMES),/bin/crisp-ssh:/bin/$(n) /bin020/crisp-ssh:/bin020/$(n))
UNIFIED_SSH_SYMLINKS := $(foreach n,$(SSH_LINK_NAMES),/apps/bin/crisp-ssh:/apps/bin/$(n) /apps/bin020/crisp-ssh:/apps/bin020/$(n))

stage-apps-sdk: $(APPS_HELP_DOCS) \
                $(VARIANT_DIR)/obj_68000/src/api/crt0.o $(VARIANT_DIR)/obj_68000/libcrisp.a \
                $(GEN_DIR)/gen_icons.h $(GEN_DIR)/crisp_ui_icons.h \
                $(wildcard ports/tcc/include/*.h) $(wildcard src/api/include/*.h) $(wildcard src/api/include/*/*.h) \
                $(patsubst %,$(VARIANT_DIR)/obj_68000/apps_bin/%,$(APPS_DISK_NAMES)) \
                $(patsubst %,$(VARIANT_DIR)/obj_68020/apps_bin/%,$(APPS_DISK_NAMES)) | $(VARIANT_DIR)
	@rm -f $(addprefix $(VARIANT_DIR)/obj_68000/apps_bin/,$(SSH_LINK_NAMES)) \
	       $(addprefix $(VARIANT_DIR)/obj_68020/apps_bin/,$(SSH_LINK_NAMES))
ifeq ($(WITH_SSH),0)
	@rm -f $(addprefix $(VARIANT_DIR)/obj_68000/apps_bin/,$(SSH_BIN_NAMES)) \
	       $(addprefix $(VARIANT_DIR)/obj_68020/apps_bin/,$(SSH_BIN_NAMES))
endif
	@rm -rf $(TCC_SDK_ROOT)
	@mkdir -p $(TCC_SDK_ROOT)/usr/include $(TCC_SDK_ROOT)/usr/lib $(TCC_SDK_ROOT)/help $(TCC_SDK_ROOT)/settings
	@cp -R src/api/include/. $(TCC_SDK_ROOT)/usr/include/
	@cp ports/tcc/include/*.h $(TCC_SDK_ROOT)/usr/include/
	@cp src/api/crisp_user.h src/kernel/include/crisp_api.h src/kernel/include/syscall.h $(GEN_DIR)/gen_icons.h $(GEN_DIR)/crisp_ui_icons.h $(TCC_SDK_ROOT)/usr/include/
	@cp $(VARIANT_DIR)/obj_68000/src/api/crt0.o $(VARIANT_DIR)/obj_68000/libcrisp.a $(TCC_SDK_ROOT)/usr/lib/
	@cp "$$($(CC) -m68000 -print-libgcc-file-name)" $(TCC_SDK_ROOT)/usr/lib/libgcc.a
	@for n in $(APP_NAMES); do \
		[ -f "src/apps/$$n/help.md" ] && cp "src/apps/$$n/help.md" "$(TCC_SDK_ROOT)/help/$$n.md" || true; \
		[ -d "src/apps/$$n/settings" ] && cp src/apps/$$n/settings/*.conf "$(TCC_SDK_ROOT)/settings/" 2>/dev/null || true; \
	done
	@for n in $(PORT_NAMES); do \
		[ -f "ports/$$n/help.md" ] && cp "ports/$$n/help.md" "$(TCC_SDK_ROOT)/help/$$n.md" || true; \
	done

.PHONY: install-apps-disk
install-apps-disk: scripts/crisp-install.py stage-apps-sdk
	python3 scripts/crisp-install.py \
		--hda $(APPS_HDA) \
		--label "$(APPS_LABEL)" \
		--blocks 16384 \
		--inodes 1024 \
		--put-dir $(VARIANT_DIR)/obj_68000/apps_bin:/bin \
		--put-dir $(VARIANT_DIR)/obj_68020/apps_bin:/bin020 \
		--put-dir $(TCC_SDK_ROOT)/help:/etc/help \
		--put-dir $(TCC_SDK_ROOT)/settings:/etc/settings \
		--put-dir $(TCC_SDK_ROOT)/usr:/usr \
		--ota-manifest-prefix /apps \
		$(if $(filter 0,$(WITH_SSH)),$(addprefix --delete ,$(SSH_DISK_PATHS)),$(addprefix --delete ,$(foreach n,$(SSH_LINK_NAMES),/bin/$(n) /bin020/$(n))) $(addprefix --symlink ,$(SSH_SYMLINKS)))

# ---- Unified Single-Disk Image (HD60: 32 MB OS + Apps + writable /home) ----

UNIFIED_ROOTFS := $(BUILD)/unified_rootfs.crispfs
UNIFIED_HDA    := $(BUILD)/HD60_the_crisp_os_unified.hda

unified: check-toolchain
	@$(MAKE) DEBUG=0 CPU=68000 build-os-arch build-apps-arch
	@$(MAKE) DEBUG=0 CPU=68020 build-os-arch build-apps-arch
	@$(MAKE) DEBUG=0 $(UNIFIED_HDA)

$(UNIFIED_ROOTFS): scripts/mkcrispfs.py scripts/crisp-install.py $(BASE_HELP_DOCS) $(FONTS_DIR)/.stamp stage-apps-sdk \
                   $(patsubst %,$(VARIANT_DIR)/obj_68000/bin/%,$(BASE_NAMES)) \
                   $(patsubst %,$(VARIANT_DIR)/obj_68020/bin/%,$(BASE_NAMES)) \
                   $(VARIANT_DIR)/obj_68000/the_crisp.bin $(VARIANT_DIR)/obj_68020/the_crisp.bin | $(VARIANT_DIR)
	@for d in $(VARIANT_DIR)/obj_68000/bin $(VARIANT_DIR)/obj_68020/bin; do \
		for f in $$d/*; do \
			[ -e "$$f" ] || continue; \
			keep=0; \
			for n in $(BASE_NAMES); do [ "$$(basename $$f)" = "$$n" ] && keep=1; done; \
			[ $$keep -eq 1 ] || rm -f "$$f"; \
		done; \
	done
	python3 scripts/mkcrispfs.py \
		--out $(UNIFIED_ROOTFS) \
		--label "$(ROOT_LABEL)" \
		--blocks 65536 \
		--inodes 2048 \
		--bin-dir $(VARIANT_DIR)/obj_68000/bin \
		--bin020-dir $(VARIANT_DIR)/obj_68020/bin \
		--help-dir docs/help \
		--apps-dir src/bin \
		--fonts-dir $(FONTS_DIR) \
		--home-ready
	python3 scripts/crisp-install.py \
		--hda $(UNIFIED_ROOTFS) \
		--put-dir $(VARIANT_DIR)/obj_68000/apps_bin:/apps/bin \
		--put-dir $(VARIANT_DIR)/obj_68020/apps_bin:/apps/bin020 \
		--put-dir $(TCC_SDK_ROOT)/help:/apps/etc/help \
		--put-dir $(TCC_SDK_ROOT)/settings:/apps/etc/settings \
		--put-dir $(TCC_SDK_ROOT)/usr:/apps/usr \
		$(if $(filter 0,$(WITH_SSH)),,$(addprefix --symlink ,$(UNIFIED_SSH_SYMLINKS)))

$(UNIFIED_HDA): $(VARIANT_DIR)/obj_68000/boot.bin $(VARIANT_DIR)/obj_68000/scsidrvr.bin $(VARIANT_DIR)/obj_68000/stage2.bin \
                $(VARIANT_DIR)/obj_68000/the_crisp.bin $(VARIANT_DIR)/obj_68020/the_crisp.bin $(UNIFIED_ROOTFS) scripts/mkimage.py
	python3 scripts/mkimage.py \
		--boot $(VARIANT_DIR)/obj_68000/boot.bin \
		--scsidrvr $(VARIANT_DIR)/obj_68000/scsidrvr.bin \
		--stage2 $(VARIANT_DIR)/obj_68000/stage2.bin \
		--kernel $(VARIANT_DIR)/obj_68000/the_crisp.bin \
		--kernel020 $(VARIANT_DIR)/obj_68020/the_crisp.bin \
		--rootfs $(UNIFIED_ROOTFS) \
		--dsk $(BUILD)/the_crisp_os.dsk \
		--hda $(UNIFIED_HDA)

# Dedicated home disk: keep user data unless the volume is still CRSPFS01.
$(HOME_HDA): scripts/mkcrispfs.py | $(BUILD)
	@magic=""; \
	if [ -f "$(HOME_HDA)" ]; then magic=$$(dd if="$(HOME_HDA)" bs=8 count=1 2>/dev/null); fi; \
	if [ ! -f "$(HOME_HDA)" ] || [ "$$magic" != "CRSPFS02" ]; then \
		python3 scripts/mkcrispfs.py --out "$(HOME_HDA)" --blocks 32768 --inodes 1024 --empty --label "$(HOME_LABEL)"; \
	else \
		python3 scripts/mkcrispfs.py --out "$(HOME_HDA)" --relabel --label "$(HOME_LABEL)"; \
	fi

size: $(VARIANT_DIR)/obj_68000/the_crisp.elf $(VARIANT_DIR)/obj_68020/the_crisp.elf
	@echo "--- [the crisp $(if $(filter 1,$(DEBUG)),debug,release) image] ---"
	@$(SIZE) $(VARIANT_DIR)/obj_68000/the_crisp.elf $(VARIANT_DIR)/obj_68020/the_crisp.elf
	@ls -lh $(DISK_DSK) $(DISK_HDA) $(HOME_HDA) $(APPS_HDA)

# Report per-app launch footprint (load bytes, BSS, stack, relocations).
audit:
	python3 scripts/app-audit.py --top 20 --flags

# Enforce the shared scroll controller instead of per-app scroll loops.
draw-audit:
	python3 scripts/draw-audit.py

disasm: $(KERNEL_ELF)
	$(OBJDUMP) -d -S $(KERNEL_ELF) | less

# Headless Snow runner. Agents should start with: python3 scripts/crisp-emu.py doctor
emu:
	python3 scripts/crisp-emu.py boot

smoke:
	python3 scripts/crisp-emu.py smoke

# clean rebuilds the OS while preserving HD40_the_crisp_home.hda!
clean:
	rm -rf $(BUILD)/obj_68000 $(BUILD)/obj_68020 $(BUILD)/debug $(BUILD)/fonts $(BUILD)/src $(BUILD)/bin \
		$(BUILD)/*.o $(BUILD)/*.bin $(BUILD)/*.elf $(BUILD)/*.map \
		$(BUILD)/rootfs.crispfs $(BUILD)/unified_rootfs.crispfs $(BUILD)/floppy_rootfs.crispfs \
		$(BUILD)/the_crisp_os*.dsk $(BUILD)/the_crisp_floppy.dsk $(BUILD)/HD60_the_crisp_os*.hda $(BUILD)/HD00_the_crisp_os*.hda

# distclean removes everything including HD40_the_crisp_home.hda
distclean:
	rm -rf $(BUILD)
