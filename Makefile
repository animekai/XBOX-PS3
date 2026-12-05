# XboxPS3 — frontend PS3 (GCM) + núcleo portable en core/.
# Toolchain: /usr/local/ps3dev (PSL1GHT, GCC 13.2 powerpc64-ps3-elf).

PS3DEV   ?= /usr/local/ps3dev
PSL1GHT  ?= $(PS3DEV)
PORTLIBS ?= $(PS3DEV)/portlibs/ppu

CC       := $(PS3DEV)/ppu/bin/powerpc64-ps3-elf-gcc
CXX      := $(PS3DEV)/ppu/bin/powerpc64-ps3-elf-g++
LD       := $(PS3DEV)/ppu/bin/powerpc64-ps3-elf-gcc
STRIP    := $(PS3DEV)/ppu/bin/powerpc64-ps3-elf-strip
FSELF    := $(PS3DEV)/bin/fself
SELF_NPDRM := $(PS3DEV)/bin/make_self_npdrm
SFO      := $(PS3DEV)/bin/sfo
PKG      := $(PS3DEV)/bin/pkg
PACKAGE_FINALIZE := $(PS3DEV)/bin/package_finalize

BUILD_STAMP ?= $(shell date +%m%d-%H%M)
PKG_NAME  := XboxPS3_v0.1_$(BUILD_STAMP).pkg
TITLE     := Xbox PS3 Port v0.1 ($(BUILD_STAMP))
APPID     := XBOXPS300
CONTENTID := UP0001-$(APPID)_00-0000000000000000
ICON0     := $(CURDIR)/assets/ICON0.PNG
PIC1      := $(CURDIR)/assets/PIC1.PNG
PKGFILES  := $(CURDIR)/pkg

OUT_DIR  := $(CURDIR)/out
BUILDDIR := $(OUT_DIR)/build
TARGET   := $(OUT_DIR)/XboxPS3

SRCS := \
	ps3/main.c \
	ps3/ps3_log.c \
	ps3/ps3_ui_xbox.c \
	ps3/ps3_romscan.c \
	ps3/ps3_disc.c \
	core/xbox_core.c

OBJS := $(SRCS:.c=.o)

INCLUDES := -Ips3 -Icore -I$(PS3DEV)/ppu/include -I$(PORTLIBS)/include
DEFS := -DPS3 -D__PS3__ -DPS3_PORT \
	-DPKG_BUILD_STAMP=\"$(BUILD_STAMP)\" -DPKG_FILE_NAME=\"$(PKG_NAME)\" \
	-DWORDS_BIGENDIAN=1 -DBYTE_ORDER=BIG_ENDIAN
CFLAGS := -O2 -mcpu=cell -std=gnu11 -Wall -Wextra -Wno-unused-parameter \
	-Wno-unused-function -Wno-sign-compare $(DEFS) $(INCLUDES)

LDFLAGS := -L$(PS3DEV)/ppu/lib -L$(PORTLIBS)/lib
LIBS := -lgcm_sys -lrsx -lsysutil -lio -laudio -lrt -llv2 -lm -lsysmodule -lnet

.PHONY: all pkg clean dirs backup_pkg deploy

all: dirs $(TARGET).elf $(TARGET).self

pkg: dirs $(TARGET).pkg

dirs:
	@mkdir -p $(OUT_DIR) $(OUT_DIR)/backups $(BUILDDIR)

ps3/%.o: ps3/%.c
	@echo "[CC-PS3]  $<"
	@$(CC) $(CFLAGS) -c $< -o $@

core/%.o: core/%.c
	@echo "[CC-CORE] $<"
	@$(CC) $(CFLAGS) -c $< -o $@

$(TARGET).elf: $(OBJS) | dirs
	@echo "[LD]      $@"
	@$(CC) $(LDFLAGS) $(OBJS) $(LIBS) -o $@

$(TARGET).self: $(TARGET).elf | dirs
	@echo "[FSELF]   $@"
	@$(FSELF) $< $@

$(TARGET).pkg: $(TARGET).elf $(ICON0) $(PIC1) $(CURDIR)/sfo.xml | dirs
	@echo "[PKG]     $(PKG_NAME)"
	@rm -rf $(BUILDDIR)/pkg
	@mkdir -p $(BUILDDIR)/pkg/USRDIR
	@echo "[SELF_NPDRM] EBOOT.BIN"
	@$(SELF_NPDRM) $(TARGET).elf $(BUILDDIR)/pkg/USRDIR/EBOOT.BIN $(CONTENTID)
	@echo "[SFO]      PARAM.SFO"
	@$(SFO) --title "$(TITLE)" --appid "$(APPID)" -f $(CURDIR)/sfo.xml $(BUILDDIR)/pkg/PARAM.SFO
	@cp -f $(ICON0) $(BUILDDIR)/pkg/ICON0.PNG
	@cp -f $(PIC1) $(BUILDDIR)/pkg/PIC1.PNG
	@if [ -d "$(PKGFILES)" ]; then cp -rf $(PKGFILES)/* $(BUILDDIR)/pkg/; fi
	@echo "[PKG]      building..."
	@$(PKG) --contentid $(CONTENTID) $(BUILDDIR)/pkg/ $(OUT_DIR)/$(PKG_NAME)
	@echo "[PKG]      finalizing (gnpdrm pattern)..."
	@cp -f $(OUT_DIR)/$(PKG_NAME) $(OUT_DIR)/$(PKG_NAME).gnpdrm.pkg
	@$(PACKAGE_FINALIZE) $(OUT_DIR)/$(PKG_NAME).gnpdrm.pkg
	@cp -f $(OUT_DIR)/$(PKG_NAME).gnpdrm.pkg $(OUT_DIR)/$(PKG_NAME)
	@cp -f $(OUT_DIR)/$(PKG_NAME) $(OUT_DIR)/backups/$(PKG_NAME)
	@echo "[OK]      $(OUT_DIR)/$(PKG_NAME)"

backup_pkg:
	@mkdir -p $(OUT_DIR)/backups
	@cp -f $(OUT_DIR)/$(PKG_NAME) $(OUT_DIR)/backups/$(PKG_NAME)

deploy: pkg backup_pkg
	@python3 tools/deploy.py $(OUT_DIR)/$(PKG_NAME)

clean:
	rm -f $(OBJS)
	rm -rf $(BUILDDIR)
	rm -f $(OUT_DIR)/*.elf $(OUT_DIR)/*.self $(OUT_DIR)/*.fake.self $(OUT_DIR)/*.pkg
