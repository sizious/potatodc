#
# PotatoDC - VMU Emulator, a DreamPotato rewrite for the Sega Dreamcast
#
#   make                          normal mode: file browser (/cd, /pc, /sd, /ide),
#                                 exit to dcload if attached, else the BIOS menu
#   make VMS=../samples/PNA.VMS   standalone mode: that file (and its .VMI) goes in
#                                 the romdisk and starts at once
#   make ... GINBOOT=path/1ST_READ.BIN
#                                 exit starts that GinBoot (the menu disc's own,
#                                 binhacked 1ST_READ.BIN) instead
#   make ... THEME=dir            theme folder (default themes/dreamagain): layout
#                                 (THEME.INI), background, font, splash, button
#                                 icons, .png or .PVR; see themes/README.md
#   make ... BKGND=file FONT=file replace one file of the theme (.png or .PVR)
#   make ... BIOS=file            embed an official VMU BIOS dump (64 KB) as
#                                 VMU_BIOS.BIN; without it the built-in BIOS
#                                 stand-ins are used. Normal mode also looks
#                                 for VMU_BIOS.BIN on /cd, /sd, /ide and /pc.
#   make ... IDE=1                also look for a G1 ATA (IDE) drive on /ide; off by
#                                 default: the probe hangs Demul (and talks to the
#                                 GD-ROM's bus on consoles without an IDE mod)
#   make cdi                      also build potatodc.cdi with mkdcdisc
#   make bin                      also build POTATODC.BIN (plain binary for Ginsu)
#
# Test builds: AUTOCOPY=1 (standalone: R then A after 3 s), AUTOCOPY=2 (R only,
# nothing written), AUTOEXIT=<seconds>.
# Change of VMS/GINBOOT: run "make clean" first.
#
# Build from a DreamSDK shell, e.g.:  dreamsdk-runner make -C dc
#

TARGET = potatodc.elf
OBJS = main.o platform.o theme.o exitgo.o ../core/vmu.o ../core/vmu_hle.o ../core/vmu_dci.o romdisk.o
KOS_ROMDISK_DIR = build/romdisk

ifdef GINBOOT
OBJS += ginboot.o
KOS_CFLAGS += -DHAVE_GINBOOT
endif
ifdef AUTOCOPY
KOS_CFLAGS += -DAUTOCOPY=$(AUTOCOPY)
endif
ifdef IDE
KOS_CFLAGS += -DWITH_IDE
endif
ifdef AUTOOPEN
KOS_CFLAGS += -DAUTOOPEN
endif
ifdef AUTOEXIT
KOS_CFLAGS += -DAUTOEXIT=$(AUTOEXIT)
endif

KOS_CFLAGS += -O2 -Wall $(EXTRA_CFLAGS)

# Theme folder (default themes/dreamagain), built into the romdisk as
# /rd/THEME: THEME.INI, BKGND, FONT, SPLASH, BTN_*... as .PVR or .png
# (converted by ../tools/png2pvr.py). BKGND= / FONT= replace one file;
# THEME= (empty) for none. See themes/README.md.
THEME ?= themes/dreamagain

all: rm-elf stage $(TARGET)

include $(KOS_BASE)/Makefile.rules

clean: rm-elf
	-rm -f $(OBJS) ginboot.o romdisk.img POTATODC.BIN
	-rm -rf build

rm-elf:
	-rm -f $(TARGET) romdisk.img romdisk.o

# The romdisk holds the standalone program, or nothing (normal mode).
stage:
	rm -rf $(KOS_ROMDISK_DIR)
	mkdir -p $(KOS_ROMDISK_DIR)
ifdef VMS
	cp "$(VMS)" $(KOS_ROMDISK_DIR)/
	for e in VMI vmi; do f="$(basename $(VMS)).$$e"; if [ -f "$$f" ]; then cp "$$f" $(KOS_ROMDISK_DIR)/; fi; done
else
	echo "PotatoDC" > $(KOS_ROMDISK_DIR)/EMPTY.TXT
endif
	sh ../tools/stage_theme.sh "$(THEME)" $(KOS_ROMDISK_DIR)/THEME "$(BKGND)" "$(FONT)"
ifdef BIOS
	cp "$(BIOS)" $(KOS_ROMDISK_DIR)/VMU_BIOS.BIN
endif

# GinBoot is stored inverted, see platform.c
# (no dependency on $(GINBOOT): "C:/..." paths break make rules; rebuilt every time)
ginboot.o: FORCE
	mkdir -p build
	python3 ginboot_inv.py "$(GINBOOT)" build/ginboot.inv
	$(KOS_BASE)/utils/bin2o/bin2o build/ginboot.inv ginboot_inv ginboot.o

$(TARGET): $(OBJS)
	kos-cc -o $(TARGET) $(OBJS) -lkosfat -Wl,--wrap=vmu_block_write -Wl,--wrap=vmu_block_read

bin: all
	$(KOS_OBJCOPY) -R .stack -O binary $(TARGET) POTATODC.BIN

# The disc also carries the VMS files the browser shows under /cd (normal
# mode): CD_DIR's contents go to the disc root. CD_DIR= (empty) for none.
CD_DIR ?= ../samples

cdi: all
	/c/DreamSDK/opt/extra/mkdcdisc/mkdcdisc.exe --allow-overwrite -e $(TARGET) -o potatodc.cdi -n "POTATODC" -N \
		$(if $(CD_DIR),-D "$(CD_DIR)")

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

FORCE:

.PHONY: stage bin cdi run FORCE
