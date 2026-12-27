# Host cross-compiler build for TinyCC (m68k + CRX1)
# Builds build/host/m68k-crisp-tcc so we can test codegen + CRX1 output rapidly
# before cross-compiling tcc natively for Crisp OS.

HOST_CC   ?= cc
HOST_CFLAGS ?= -O2 -Wall -Wno-unused-function -Wno-unused-variable -Wno-sign-compare -g
BUILD_DIR := ../../build/host
SRC_DIR   := $(BUILD_DIR)/tcc-build
HOST_TCC  := $(BUILD_DIR)/m68k-crisp-tcc

UPSTREAM  := upstream
PATCHES   := $(wildcard patches/*.patch)
EXTRA_SRCS := config.h tccdefs_.h m68k-gen.c m68k-link.c crisp_crx1.c

.PHONY: all clean host-src

all: $(HOST_TCC)

host-src: $(SRC_DIR)/.patched

$(SRC_DIR)/.patched: $(PATCHES) $(EXTRA_SRCS)
	@rm -rf $(SRC_DIR)
	@mkdir -p $(SRC_DIR)
	@cp $(UPSTREAM)/*.c $(UPSTREAM)/*.h $(UPSTREAM)/*.def $(SRC_DIR)/
	@for p in $(PATCHES); do \
		[ -f "$$p" ] || continue; \
		( cd $(SRC_DIR) && patch -p1 < "$(abspath $$p)" ); \
	done
	@cp $(EXTRA_SRCS) $(SRC_DIR)/
	@touch $@

$(HOST_TCC): $(SRC_DIR)/.patched
	@mkdir -p $(BUILD_DIR)
	$(HOST_CC) $(HOST_CFLAGS) -DONE_SOURCE=1 -I$(SRC_DIR) \
		$(SRC_DIR)/tcc.c -lm -o $@

clean:
	rm -rf $(SRC_DIR) $(HOST_TCC)
