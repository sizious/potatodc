#
# PotatoDC - VMU Emulator, a DreamPotato rewrite for the Sega Dreamcast
#
#   make                          normal mode: file browser (/cd, /pc, /sd),
#                                 exit to dcload if attached, else the BIOS menu
#   make VMS=cd_root/roms/PNA.VMS      standalone mode: that file (.VMS and its .VMI,
#                                 a .DCI or a .VMU) goes in the romdisk and starts at once
#   make PROGRAM=/VMU/NOICE.VMS   standalone mode, the program staying a file on
#                                 the disc (path from the disc root; without an
#                                 extension: NOICE.VMS, .DCI or .VMU). Forward slashes.
#   make ... EXITPROGRAM=/cd/1ST_READ.BIN
#                                 exit program, read at exit time from that
#                                 KOS path (/cd, /pc, /sd...) and started in
#                                 place of dcload or the BIOS; nothing is
#                                 embedded. Without it, a PotatoDC started by a
#                                 Ginsu menu reads GinBoot from /cd/1ST_READ.BIN
#   make ... EXITPROGRAM_EMBED=path/1ST_READ.BIN
#                                 embeds that exit program (e.g. the Ginsu
#                                 disc's own binhacked GinBoot) as the exit's
#                                 fallback, when the file above can't be used
#   make ... THEME=dir            theme folder (default themes/default): layout
#                                 (theme.ini), background, font, splash, button
#                                 icons, .png or .pvr; see themes/README.md
#   make ... MAIN=file FONT=file  replace one file of the theme (.png or .pvr)
#   make ... BIOS=file            embed an official VMU BIOS dump (64 KB) as
#                                 VMU_BIOS.BIN; without it the built-in BIOS
#                                 stand-ins are used. Normal mode also looks
#                                 for VMU_BIOS.BIN on /cd, /sd and /pc.
#   make ... IDE=1                also look for a G1 ATA (IDE) drive on /ide; off by
#                                 default: the probe hangs Demul (and talks to the
#                                 GD-ROM's bus on consoles without an IDE mod)
#   make cdi                      also build build/potatodc.cdi (mkdcdisc); the
#                                 contents of CD_DIR (default cd_root/, if present) go on the disc
#   make bin                      also build build/POTATODC.BIN (plain binary for Ginsu)
#   make ... VERSION=1.001        version number (default below): "v1.001 (YYYYMMDD)"
#                                 on screen, V1.001 in the disc's IP.BIN
#   make test                     build the PC test tools (build/test/) and run hletest
#   make clean
#
# Test builds: AUTOOPEN=1 (normal mode: opens /cd, starts the first file),
# AUTOPLAY=1 (presses A and the D-pad like test/vmubatch.c), AUTOMENU=1
# (opens the START menu after 5 s, then VMU: next),
# AUTOCOPY=1 (standalone: opens the copy screen after 3 s, then A), AUTOCOPY=2
# (the copy screen only, nothing written), AUTOEXIT=<seconds>, DEBUG=1 (-O0
# and debug info, and gdb_init() at start-up: PotatoDC waits for GDB over
# dcload or serial), EXTRA_CFLAGS=...
# Change of VMS, EXITPROGRAM_EMBED, BIOS or the defines: run "make clean" first.
#
# Everything the build makes goes to build/.
#

# PotatoDC's version, shown as "v1.000 (YYYYMMDD)" (the build date) and put
# in the disc's IP.BIN (product version V1.000, release date YYYYMMDD)
VERSION    = 1.000
BUILD_DATE := $(shell date +%Y%m%d)

B       = build
TARGET  = $(B)/potatodc.elf
OBJS    = $(B)/dc/main.o $(B)/dc/platform.o $(B)/dc/theme.o $(B)/dc/save.o $(B)/dc/exitgo.o $(B)/dc/version.o \
          $(B)/core/vmu.o $(B)/core/vmu_hle.o $(B)/core/vmu_dci.o $(B)/core/vmu_image.o $(B)/romdisk.o \
          $(B)/exitprog_cfg.o $(B)/bincheck/bincheck.o $(B)/bincheck/scramble.o
ROMDISK = $(B)/romdisk

ifdef GINBOOT
$(error GINBOOT was renamed: EXITPROGRAM_EMBED=file embeds the exit program, EXITPROGRAM=/cd/... only reads it at exit)
endif
ifdef EXITPROGRAM_EMBED
OBJS += $(B)/exitprog.o
KOS_CFLAGS += -DHAVE_EXIT_EMBED
endif
ifdef AUTOCOPY
KOS_CFLAGS += -DAUTOCOPY=$(AUTOCOPY)
endif
ifdef IDE
KOS_CFLAGS += -DWITH_IDE
endif
ifdef AUTOPLAY
KOS_CFLAGS += -DAUTOPLAY
endif
ifdef AUTOMENU
KOS_CFLAGS += -DAUTOMENU
endif
ifdef AUTOOPEN
KOS_CFLAGS += -DAUTOOPEN
endif
ifdef AUTOEXIT
KOS_CFLAGS += -DAUTOEXIT=$(AUTOEXIT)
endif
OPTIMIZE = -O2
ifdef DEBUG
KOS_CFLAGS += -DDEBUG -g
OPTIMIZE = -O0                          # GDB: every variable and line as written
endif

KOS_CFLAGS += $(OPTIMIZE) -Wall -I$(KOS_PORTS)/include $(EXTRA_CFLAGS)   # kos-ports: libpng (theme PNGs at runtime)

# Theme folder, built into the romdisk as /rd/theme (see themes/README.md);
# THEME= (empty) for none.
THEME ?= themes/default

# The disc also carries the VMS/DCI files the browser shows under /cd (normal
# mode): CD_DIR's contents go to the disc root. CD_DIR= (empty) for none.
# Default: cd_root/ when it exists (it is not in the repository).
CD_DIR ?= $(wildcard cd_root)

MKDCDISC ?= /opt/extra/mkdcdisc/mkdcdisc.exe

all: rm-elf stage $(TARGET)

include $(KOS_BASE)/Makefile.rules

# ---------------------------------------------------------------- compile --

$(B)/%.o: src/%.c
	@mkdir -p $(dir $@)
	kos-cc $(CFLAGS) $(CPPFLAGS) -c $< -o $@

# version.c holds the version and the build date: compiled on every build
$(B)/dc/version.o: FORCE
$(B)/dc/version.o: CPPFLAGS += -DPOTATO_VERSION='"$(VERSION)"' -DPOTATO_DATE='"$(BUILD_DATE)"'

# PROGRAM= (a path on the disc, read at start-up): only main.c uses it. It is
# passed without "/cd/" or its leading "/" (main.c reads it from the disc
# root), else MSYS turns "/VMU/X.VMS" into a Windows path for the compiler.
ifdef PROGRAM
PROGRAM_REL = $(patsubst /%,%,$(patsubst /cd/%,%,$(PROGRAM)))
$(B)/dc/main.o: CPPFLAGS += -DPROGRAM_PATH='"$(PROGRAM_REL)"'
endif

$(B)/%.o: src/%.s
	@mkdir -p $(dir $@)
	$(KOS_AS) $(KOS_AFLAGS) $< -o $@

$(TARGET): $(OBJS)
	kos-cc -o $(TARGET) $(OBJS) -L$(KOS_PORTS)/lib -lpng -lz -lkosfat -lm -Wl,--wrap=vmu_block_write -Wl,--wrap=vmu_block_read -Wl,--wrap=cdrom_reinit

# ---------------------------------------------------------------- romdisk --

# The romdisk holds the standalone program (or nothing: normal mode), the
# theme and the optional BIOS. Rebuilt every time.
stage:
	rm -rf $(ROMDISK)
	mkdir -p $(ROMDISK)
ifdef VMS
	cp "$(VMS)" $(ROMDISK)/
	for e in VMI vmi; do f="$(basename $(VMS)).$$e"; if [ -f "$$f" ]; then cp "$$f" $(ROMDISK)/; fi; done
else
	echo "PotatoDC" > $(ROMDISK)/EMPTY.TXT
endif
	sh tools/stage_theme.sh "$(THEME)" $(ROMDISK)/theme "$(MAIN)" "$(FONT)"
ifdef BIOS
	cp "$(BIOS)" $(ROMDISK)/VMU_BIOS.BIN
endif

$(B)/romdisk.o: stage
	$(KOS_GENROMFS) -f $(B)/romdisk.img -d $(ROMDISK) -v -x .gitignore -x .DS_Store -x Thumbs.db
	$(KOS_BASE)/utils/bin2c/bin2c $(B)/romdisk.img $(B)/romdisk_tmp.c romdisk
	kos-cc -o $(B)/romdisk_tmp.o -c $(B)/romdisk_tmp.c
	$(KOS_CC) -o $@ -r $(B)/romdisk_tmp.o $(KOS_LIB_PATHS) -Wl,--whole-archive -lromdiskbase -nostdlib
	rm $(B)/romdisk_tmp.c $(B)/romdisk_tmp.o

# The embedded exit program is stored inverted, see src/dc/platform.c
# (no dependency on $(EXITPROGRAM_EMBED): "C:/..." paths break make rules; rebuilt every time)
$(B)/exitprog.o: FORCE
	@mkdir -p $(B)
	python3 tools/exitprog_inv.py "$(EXITPROGRAM_EMBED)" $(B)/exitprog.inv
	$(KOS_BASE)/utils/bin2o/bin2o $(B)/exitprog.inv exitprog_inv $@

# The exit program's path (EXITPROGRAM) and the embedded one's file name, for
# the About screen ("Exit: 1ST_READ.BIN"); "" when not set. Written by the
# shell's printf, not passed with -D: MSYS would turn "/cd/..." into a
# Windows path for the compiler. Rebuilt every time.
$(B)/exitprog_cfg.o: FORCE
	@mkdir -p $(B)
	printf 'const char exit_program_path[] = "%s";\nconst char exit_embed_name[] = "%s";\n' \
		"$(EXITPROGRAM)" "$(notdir $(EXITPROGRAM_EMBED))" > $(B)/exitprog_cfg.c
	kos-cc -c $(B)/exitprog_cfg.c -o $@

# ---------------------------------------------------------------- outputs --

bin: all
	$(KOS_OBJCOPY) -R .stack -O binary $(TARGET) $(B)/POTATODC.BIN

cdi: all
	$(MKDCDISC) --allow-overwrite -e $(TARGET) -o $(B)/potatodc.cdi -n "POTATODC" -a "SIZIOUS" \
		-P V$(VERSION) -r $(BUILD_DATE) -N \
		$(if $(CD_DIR),-D "$(CD_DIR)")

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

# ---------------------------------------------------------------- PC tests --

# Host tools (the shell's own gcc): see test/. hletest runs the BIOS checks.
HOSTCC   ?= gcc
CORE_SRC  = src/core/vmu.c src/core/vmu_hle.c src/core/vmu_dci.c src/core/vmu_image.c

test:
	@mkdir -p $(B)/test
	$(HOSTCC) -std=c89 -O2 -Wall -o $(B)/test/vmurun.exe   test/vmurun.c   $(CORE_SRC)
	$(HOSTCC) -std=c89 -O2 -Wall -o $(B)/test/vmubatch.exe test/vmubatch.c $(CORE_SRC)
	$(HOSTCC) -std=c89 -O2 -Wall -o $(B)/test/hletest.exe  test/hletest.c  $(CORE_SRC)
	$(HOSTCC) -O2 -DVMUE_TRACE   -o $(B)/test/vmutrace.exe test/vmutrace.c $(CORE_SRC)
	$(B)/test/hletest.exe

# ---------------------------------------------------------------- misc -----

rm-elf:
	-rm -f $(TARGET) $(B)/romdisk.img $(B)/romdisk.o

clean:
	-rm -rf $(B)

FORCE:

.PHONY: all stage bin cdi run test rm-elf clean FORCE
