# XboxPS3 - dashboard GCM/RSX para PlayStation 3 - v0.1
VER_NUM   := 0.1
BUILD_TAG := $(CURDIR)/.build_timestamp
# Un unico timestamp por compilacion: make y make pkg deben coincidir.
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

# Solo frontend: sin core Saturn, sin libretro, sin BIOS.
SRCS_CPP := src/main.cpp src/ps3_log.cpp
OBJS     := $(SRCS_CPP:.cpp=.o)

PS3_DEFS := -DPS3 -D__PS3__ -D__PSL1GHT__ -DNDEBUG \
	-DPKG_BUILD_STAMP='"$(BUILD_ID)"' -DPKG_FILE_NAME='"$(PKG_NAME)"'
WARN      := -Wall -Wno-unused-parameter -Wno-unused-variable
FLAGS     := -O2 -mcpu=cell -fno-strict-aliasing -fsigned-char $(WARN) $(PS3_DEFS)
INC       := -I$(PS3DEV)/ppu/include -I$(CURDIR)/src

LDFLAGS := -L$(PSL1GHT)/ppu/lib -L$(PORTLIBS)/lib -L$(PS3DEV)/ppu/lib
LIBS    := -lgcm_sys -lio -lsysutil -lsysmodule -lrsx -lrt -llv2 \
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
	@$(CXX) $(FLAGS) $(INC) -std=gnu++11 -c $< -o $@

clean:
	@rm -f $(OBJS)
	@rm -f $(OUT_DIR)/*.elf $(OUT_DIR)/*.self $(OUT_DIR)/*.fake.self \
	       $(OUT_DIR)/*.pkg EBOOT.BIN

.PHONY: all pkg clean FORCE

# El sello del build se compila dentro de estos objetos.
src/main.o src/ps3_log.o: FORCE
