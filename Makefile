# SPDX-License-Identifier: MIT
# Hako: the loader, the launcher, the SDK's example apps. See README.md.
#
#   make             every app (launcher/, examples/*): work/apps/NAME/APP.BIN
#   make image       work/image/ELZ_1.BIN: the loader, the file the unit's SYSTEM UPDATE flashes
#   make disk        work/disk/: what goes on the unit's disk (the launcher, STOCK)
#   make test        the host tests (tests/host/run.sh): the last line must say ALL PASS
#   make check       nothing built calls outside itself (`hako check`)
#   make clean
#
# The compiler: toolchain/build-gcc-tic6x.sh builds it into third_party/tic6x; HAKO_GCC names
# another prefix. Builds use -j4 at most on a shared machine.

HAKO_GCC ?= third_party/tic6x
GCC6X   := $(HAKO_GCC)/bin/tic6x-elf-gcc
AR6X    := $(HAKO_GCC)/bin/tic6x-elf-ar
HAKO    := python3 -I tools/bin/hako
VERSION := 0.2.0

# Only a compiler with toolchain/gcc-c6x-dp2-cost.patch in it: GCC 15 without it builds code
# that runs wrong without a warning. The build script names its compiler "hako: dp2" and
# leaves HAKO_PATCHES beside it (a compiler patched another way passes with that file).
ifneq ($(wildcard $(GCC6X)),)
ifeq ($(shell $(GCC6X) --version | grep -q ': dp2' || grep -qs gcc-c6x-dp2-cost $(HAKO_GCC)/HAKO_PATCHES $(HAKO_GCC)/ELZ_PATCHES && echo ok),)
$(error $(GCC6X) lacks toolchain/gcc-c6x-dp2-cost.patch: rebuild it with toolchain/build-gcc-tic6x.sh)
endif
endif

.PHONY: all apps image disk test check clean
all: apps

# Which build runs: `hako hello` prints it (the commit, -dirty, the time it was built)
APP_BUILD := $(shell git describe --always --dirty 2>/dev/null || echo unknown)@$(shell date +%m-%d.%H:%M)
EXT_INC := -Isdk/usbhost -Isdk/ext/tinyusb/src -Isdk/ext/fatfs
CFLAGS6X := -march=c674x -O2 -std=gnu99 -Isdk $(EXT_INC) -ffunction-sections -fdata-sections \
            -DAPP_BUILD='"$(APP_BUILD)"' -DHAKO_VERSION='"$(VERSION)"'
LDFLAGS6X := -nostartfiles -T sdk/gcc/app.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments
APP_ORIGIN := -Wl,--defsym=APP_ORIGIN=0xC1800000 -Wl,--defsym=APP_LENGTH=0x02700000
ORIGIN_launcher := -Wl,--defsym=APP_ORIGIN=0xC3F00000 -Wl,--defsym=APP_LENGTH=0x00100000
SDK_H := $(wildcard sdk/*.h) $(wildcard sdk/gcc/*)

# Third-party code an app opts into (sdk/ext/README.md): LIBS_<name> := usbhost fatfs
USBHOST_SRC := $(addprefix sdk/ext/tinyusb/src/,tusb.c common/tusb_fifo.c host/usbh.c host/hub.c \
               class/msc/msc_host.c class/midi/midi_host.c portable/mentor/musb/hcd_musb.c)
FATFS_SRC := sdk/ext/fatfs/ff.c sdk/ext/fatfs/ffunicode.c
work/lib/usbhost.a: $(USBHOST_SRC) $(wildcard sdk/usbhost/*.h) sdk/cc.h
work/lib/fatfs.a: $(FATFS_SRC) $(wildcard sdk/ext/fatfs/*.h)
work/lib/%.a:
	@rm -rf work/lib/$* && mkdir -p work/lib/$*
	@for f in $(filter %.c,$^); do $(GCC6X) $(CFLAGS6X) -w -c $$f -o work/lib/$*/$$(echo $$f | tr / _ | sed 's/\.c$$/.o/') || exit 1; done
	$(AR6X) rcs $@ work/lib/$*/*.o

# The apps: launcher/ and each examples/NN-name/ (the app's name is the part after the number)
EXAMPLES := $(patsubst examples/%/main.c,%,$(wildcard examples/*/main.c))
app_name = $(word 2,$(subst -, ,$(1)))
LIBS_launcher := fatfs usbhost
LIBS_04-files := fatfs
LIBS_05-usbhost := usbhost fatfs
LIBS_stock := fatfs
# $(call APP_RULES,NAME,SOURCE_DIR,LIBS)
define APP_RULES
work/apps/$(1)/APP.BIN: $(wildcard $(2)/*.c) $(wildcard $(2)/*.h) $(SDK_H) $(3:%=work/lib/%.a) tools/hako/appfile.py
	@[ -x $(GCC6X) ] || { echo "no compiler at $(GCC6X): toolchain/build-gcc-tic6x.sh"; exit 1; }
	@mkdir -p $$(@D)
	$(GCC6X) $(CFLAGS6X) -Wall -Wno-unused-function $(LDFLAGS6X) $(or $(ORIGIN_$(1)),$(APP_ORIGIN)) \
	    -o $$(@D)/app.out -Wl,-Map=$$(@D)/app.map sdk/gcc/crt0.S sdk/gcc/start.c $(wildcard $(2)/*.c) $(3:%=work/lib/%.a) -lm
	$(HAKO) pack $$(@D)/app.out $$@
endef
APPS :=
ifneq ($(wildcard launcher/main.c),)
$(eval $(call APP_RULES,launcher,launcher,$(LIBS_launcher)))
APPS += launcher
endif
ifneq ($(wildcard stock/main.c),)
$(eval $(call APP_RULES,stock,stock,$(LIBS_stock)))
APPS += stock
endif
$(foreach e,$(EXAMPLES),$(eval $(call APP_RULES,$(call app_name,$(e)),examples/$(e),$(LIBS_$(e)))))
APPS += $(foreach e,$(EXAMPLES),$(call app_name,$(e)))
apps: $(APPS:%=work/apps/%/APP.BIN)

# The loader (loader/): linked where the bootloader's image runs, its start-up without the
# apps' guard (sdk/gcc/start.c, GCC_LOADER); `hako image` wraps it as the update file
ifneq ($(wildcard loader/loader.c),)
work/loader/app.out: $(wildcard loader/*.c) $(SDK_H)
	@[ -x $(GCC6X) ] || { echo "no compiler at $(GCC6X): toolchain/build-gcc-tic6x.sh"; exit 1; }
	@mkdir -p $(@D)
	$(GCC6X) $(CFLAGS6X) -DGCC_LOADER -Wall -Wno-unused-function $(LDFLAGS6X) \
	    -Wl,--defsym=APP_ORIGIN=0xC141B480 -Wl,--defsym=APP_LENGTH=0x00100000 \
	    -o $@ -Wl,-Map=$(@D)/app.map sdk/gcc/crt0.S sdk/gcc/start.c $(wildcard loader/*.c) -lm
image: work/image/ELZ_1.BIN
work/image/ELZ_1.BIN: work/loader/app.out tools/hako/image.py
	@mkdir -p $(@D)
	$(HAKO) check $<
	$(HAKO) image $< $@ --version $(VERSION)
endif

# The disk: APP.BIN (the launcher, as the loader reads it), STOCK/STOCK.APP (LZ4: the launcher
# unpacks it) and STOCK/ for the owner's own firmware file. The examples stay off it: they are for
# developers, who run them from RAM (`hako run`), and an owner's disk is small (8 MB).
disk: apps
	@rm -rf work/disk && mkdir -p work/disk/STOCK
	cp work/apps/launcher/APP.BIN work/disk/APP.BIN
	@for a in stock; do n=$$(echo $$a | tr a-z A-Z); mkdir -p work/disk/$$n; \
	    $(HAKO) pack --lz4 work/apps/$$a/APP.BIN work/disk/$$n/$$n.APP || exit 1; done
	cp docs/STOCK.TXT work/disk/STOCK/README.TXT
	@cd work/disk && sha256sum APP.BIN */*.APP

check: apps $(if $(wildcard loader/loader.c),image)
	$(HAKO) check work/apps/*/app.out $(if $(wildcard loader/loader.c),work/loader/app.out)

test:
	tests/host/run.sh

clean:
	rm -rf work/apps work/lib work/loader work/image work/disk work/host
