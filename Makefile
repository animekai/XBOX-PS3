# XboxPS3 — wrapper de compilación.
# El build real vive en ps3/XboxPS3/Makefile y enlaza el núcleo portable de core/.

PS3DEV   ?= /usr/local/ps3dev
PSL1GHT  ?= $(PS3DEV)
PORTLIBS ?= $(PS3DEV)/portlibs/ppu

export PS3DEV PSL1GHT PORTLIBS

FRONTEND := ps3/XboxPS3

.PHONY: all pkg clean deploy

all:
	$(MAKE) -C $(FRONTEND) all

pkg:
	$(MAKE) -C $(FRONTEND) pkg

deploy: pkg
	PS3_IP="$(PS3_IP)" sh $(FRONTEND)/tools/deploy.sh

clean:
	$(MAKE) -C $(FRONTEND) clean
