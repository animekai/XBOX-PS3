# XboxPS3 - dashboard GCM/RSX + core emulador - v0.1
VER_NUM   := 0.1
BUILD_TAG := $(CURDIR)/.build_timestamp
TIMESTAMP := $(shell date +"%m%d-%H%M" | tee $(BUILD_TAG))
BUILD_ID  := v$(VER_NUM) ($(TIMESTAMP))
FILE_TAG  := v$(VER_NUM)_$(TIMESTAMP)
TITLE     := XboxPS3 $(BUILD_ID)
APPID     := XBOXPS300
CONTENTID := UP0001-$(APPID)_00-0000000000000000
PKG_NAME  := XboxPS3_$(FILE_TAG).pkg
OUT_DIR   := $(CURDIR)/out
TARGET    := $(OUT_DIR)/XboxPS3_$(FILE_TAG)

PS3DEV   ?= /usr/local/ps3dev
PSL1GHT  ?= $(PS3DEV)
PORTLIBS ?= $(PS3DEV)/portlibs/ppu
CC       := $(PS3DEV)/ppu/bin/ppu-gcc
CXX      := $(PS3DEV)/ppu/bin/ppu-g++

# Fuentes: frontend + core emulador (Fase 1)
CORE_DIR  := ../../core
SRCS_CPP  := src/main.cpp src/ps3_log.cpp
SRCS_C    := $(CORE_DIR)/vm_ps3.c \
             $(CORE_DIR)/cpu_interp.c \
             $(CORE_DIR)/xbe_ps3.c \
             $(CORE_DIR)/xbox_core.c \
             $(CORE_DIR)/game_info.c \
             $(CORE_DIR)/kernel_ps3/kernel_ps3.c \
             $(CORE_DIR)/kernel_ps3/export_resolver.c \
             $(CORE_DIR)/kernel_ps3/xboxkrnl_ordinals.c \
             $(CORE_DIR)/kernel_ps3/d3d8_hle.c

OBJS_CPP  := $(SRCS_CPP:.cpp=.o)
OBJS_C    := $(SRCS_C:.c=.o)
OBJS      := $(OBJS_CPP) $(OBJS_C)

PS3_DEFS := -DPS3 -D__PS3__ -D__PSL1GHT__ -DNDEBUG \
	-DPKG_BUILD_STAMP='"$(BUILD_ID)"' -DPKG_FILE_NAME='"$(PKG_NAME)"'
WARN      := -Wall -Wno-unused-parameter -Wno-unused-variable -Wno-unused-function
CFLAGS    := -O2 -mcpu=cell -fno-strict-aliasing -fsigned-char $(WARN) $(PS3_DEFS)
CXXFLAGS  := $(CFLAGS) -std=gnu++11
INC       := -I$(PS3DEV)/ppu/include -I$(CURDIR)/src -I$(CORE_DIR)

LDFLAGS := -L$(PSL1GHT)/ppu/lib -L$(PORTLIBS)/lib -L$(PS3DEV)/ppu/lib
LIBS    := -lgcm_sys -lio -lsysutil -lnet -lsysmodule -lrsx -lrt -llv2 \
           -lpthread -lstdc++ -lm -lc

PKGFILES := pkg
ICON0    := $(CURDIR)/pkg/ICON0.PNG
include $(PSL1GHT)/ppu_rules

all: $(OUT_DIR) $(TARGET).elf $(TARGET).self

pkg: $(OUT_DIR) $(TARGET).pkg
	@mkdir -p backups
	@cp $(TARGET).pkg backups/
	@rm -f $(TARGET).gnpdrm.pkg $(TARGET).elf $(TARGET).self $(TARGET).fake.self EBOOT.BIN
	@echo "PKG listo: $(TARGET).pkg"

$(OUT_DIR):
	@mkdir -p $(OUT_DIR)

$(TARGET).elf: $(OBJS)
	@echo "[LD] $@"
	@$(CXX) $(LDFLAGS) $(OBJS) $(LIBS) -o $@

src/%.o: src/%.cpp
	@echo "[CXX] $<"
	@$(CXX) $(CXXFLAGS) $(INC) -c $< -o $@

$(CORE_DIR)/%.o: $(CORE_DIR)/%.c
	@echo "[CC] $<"
	@$(CC) $(CFLAGS) $(INC) -c $< -o $@

$(CORE_DIR)/kernel_ps3/%.o: $(CORE_DIR)/kernel_ps3/%.c
	@echo "[CC] $<"
	@$(CC) $(CFLAGS) $(INC) -c $< -o $@

clean:
	@rm -f $(OBJS)
	@rm -f $(OUT_DIR)/*.elf $(OUT_DIR)/*.self $(OUT_DIR)/*.fake.self \
	       $(OUT_DIR)/*.pkg EBOOT.BIN

.PHONY: all pkg clean FORCE

src/main.o src/ps3_log.o: FORCE