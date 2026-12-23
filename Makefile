# Avatar Studio
#   make deps   fetch third-party code and the OpenOrbis toolchain
#   make test   build for this computer and run every test
#   make pkg    build the PS4 package into build/

BUILD := build
TP    := third_party
JPEG  := $(addprefix $(TP)/libjpeg-turbo/, jcomapi.c jdapimin.c jdapistd.c jdatasrc.c jdcoefct.c jdcolor.c \
         jddctmgr.c jdhuff.c jdinput.c jdmainct.c jdmarker.c jdmaster.c jdmerge.c jdphuff.c jdpostct.c \
         jdsample.c jerror.c jidctflt.c jidctfst.c jidctint.c jidctred.c jquant1.c jquant2.c jutils.c \
         jmemmgr.c jmemnobs.c jaricom.c jdarith.c jsimd_none.c)
WEBP  := $(wildcard $(TP)/libwebp/src/dec/*.c $(TP)/libwebp/src/demux/*.c $(TP)/libwebp/src/dsp/*.c \
         $(TP)/libwebp/src/utils/*.c)
CORE  := $(wildcard src/core/*.cpp)
UI    := $(wildcard src/ui/*.cpp)

INC   := -I$(BUILD)/gen -I$(TP)/stb -I$(TP)/libjpeg-turbo -I$(TP)/libwebp -I$(TP)/libwebp/src
WARN  := -Wall -Wextra -Wno-unused-parameter
CSTD  := -std=gnu11 -O2
CXXSTD:= -std=c++17 -O2 -fno-exceptions -fno-rtti $(WARN)

HOST_SAN ?=
HOST  := $(BUILD)/host$(if $(HOST_SAN),-checked)
HCC   := clang $(HOST_SAN) -g $(INC)
HCXX  := clang++ $(HOST_SAN) -g $(INC)
obj    = $(patsubst %,$(1)/%.o,$(2))

.PHONY: all deps test shots pkg clean
all: pkg

deps:
	tools/fetch_deps.sh

$(BUILD)/gen/jconfig.h: tools/jpeg_config.sh
	tools/jpeg_config.sh $(TP)/libjpeg-turbo $(BUILD)/gen

$(HOST)/%.c.o: %.c $(BUILD)/gen/jconfig.h
	@mkdir -p $(@D)
	@$(HCC) $(CSTD) -c $< -o $@
$(HOST)/%.cpp.o: %.cpp $(BUILD)/gen/jconfig.h
	@mkdir -p $(@D)
	@$(HCXX) $(CXXSTD) -MMD -MP -c $< -o $@
$(HOST)/%.S.o: %.S $(wildcard assets/*)
	@mkdir -p $(@D)
	@$(HCC) -c $< -o $@

LIBS_H := $(call obj,$(HOST),$(JPEG) $(WEBP))
$(HOST)/core_test: $(call obj,$(HOST),$(CORE) tests/core_test.cpp) $(LIBS_H)
	@$(HCXX) $^ -o $@ -lpthread -lm

SUITES := decoding editing textures storing listing naming
.PHONY: $(addprefix test-,$(SUITES))
$(BUILD)/samples/.done: tests/make_samples.py
	python3 tests/make_samples.py $(BUILD)/samples && touch $@
$(addprefix test-,$(SUITES)): test-%: $(HOST)/core_test $(BUILD)/samples/.done
	@rm -rf $(BUILD)/scratch/$* && mkdir -p $(BUILD)/scratch/$*
	@$(HOST)/core_test $(BUILD)/samples $(BUILD)/scratch/$* $*
	@if [ $* = textures ]; then python3 tests/check_dds.py $(BUILD)/scratch/$*; fi
$(HOST)/ui_test: $(call obj,$(HOST),$(CORE) $(UI) src/ui/assets.S tests/ui_test.cpp) $(LIBS_H)
	@$(HCXX) $^ -o $@ -lpthread -lm
# Also saves a screenshot of every state in build/shots. PHOTOS=folder uses your own p01.jpg...
PHOTOS ?= $(BUILD)/samples
test-ui: $(HOST)/ui_test $(BUILD)/samples/.done
	@rm -rf $(BUILD)/scratch/ui $(BUILD)/shots && mkdir -p $(BUILD)/scratch/ui $(BUILD)/shots
	@$(HOST)/ui_test $(BUILD)/samples $(BUILD)/scratch/ui $(BUILD)/shots $(PHOTOS)
.PHONY: test-ui

# The PS4 program's own files, built for this computer against stand-ins for
# the PS4 system calls.
FAKE     := $(BUILD)/fake-ps4
FAKE_DIR := $(BUILD)/scratch/ps4
FAKE_SRC := $(CORE) $(UI) src/ui/assets.S src/ps4/main.cpp src/ps4/heap.cpp src/ps4/video.cpp src/ps4/menu_report.cpp src/ps4/start_log.cpp tests/ps4_test.cpp
$(FAKE)/%.cpp.o: %.cpp $(BUILD)/gen/jconfig.h
	@mkdir -p $(@D)
	@clang++ -g $(INC) $(CXXSTD) -DAV_PS4 -DAV_TEST_FOLDER='"$(FAKE_DIR)"' $(if $(findstring src/ps4/main,$<),-Dmain=ps4_main) \
	  -idirafter toolchain/include -MMD -MP -c $< -o $@
$(FAKE)/%.S.o: %.S $(wildcard assets/*)
	@mkdir -p $(@D)
	@clang -c $< -o $@
$(FAKE)/ps4_test: $(call obj,$(FAKE),$(FAKE_SRC)) $(LIBS_H)
	@clang++ $^ -o $@ -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free -lpthread -lm
test-ps4: $(FAKE)/ps4_test $(BUILD)/samples/.done
	@rm -rf $(FAKE_DIR) && mkdir -p $(FAKE_DIR) $(BUILD)/shots-ps4
	@$(FAKE)/ps4_test $(PHOTOS)/$(if $(wildcard $(PHOTOS)/p01.jpg),p01.jpg,photo.jpg) $(BUILD)/shots-ps4
.PHONY: test-ps4
test: $(addprefix test-,$(SUITES)) test-ui test-ps4

# ---- PS4 -------------------------------------------------------------------

TITLE      := Avatar Studio
VERSION    := 1.05
TITLE_ID   := AVST00001
CONTENT_ID := IV0000-$(TITLE_ID)_00-AVATARSTUDIO0000

OO    := $(abspath toolchain)
export OO_PS4_TOOLCHAIN := $(OO)
export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT := 1
OOBIN := $(OO)/bin/$(if $(filter Darwin,$(shell uname -s)),macos,linux)
PS4   := $(BUILD)/ps4
ROOT  := $(PS4)/pkg
PKG   := $(BUILD)/avatar-studio.pkg

JBC      := $(addprefix $(TP)/libjbc/,jailbreak.c kernelrw.c utils.c)
PS4_SRC  := $(CORE) $(UI) $(wildcard src/ps4/*.cpp) src/ui/assets.S $(JPEG) $(WEBP) $(JBC)
PS4_ARCH := --target=x86_64-pc-freebsd12-elf -march=btver2 -fPIC -funwind-tables -isysroot $(OO) \
            -isystem $(OO)/include -D_GNU_SOURCE -DAV_PS4
PS4_CC   := clang $(PS4_ARCH) $(INC) $(CSTD)
PS4_CXX  := clang++ --target=x86_64-pc-freebsd12-elf -nostdinc++ -isystem $(OO)/include/c++/v1 $(PS4_ARCH) $(INC) -I$(TP)/libjbc $(CXXSTD)
PS4_LIBS := -lc -lkernel -lc++ -lSceVideoOut -lScePad -lSceUserService -lSceSystemService -lSceSysmodule -lSceNet -lSceNetCtl

$(PS4)/%.c.o: %.c $(BUILD)/gen/jconfig.h
	@mkdir -p $(@D)
	@$(PS4_CC) -c $< -o $@
$(PS4)/%.cpp.o: %.cpp $(BUILD)/gen/jconfig.h
	@mkdir -p $(@D)
	@$(PS4_CXX) -MMD -MP -c $< -o $@
$(PS4)/%.S.o: %.S $(wildcard assets/*)
	@mkdir -p $(@D)
	@clang --target=x86_64-pc-freebsd12-elf -c $< -o $@

$(PS4)/avatar.elf: $(call obj,$(PS4),$(PS4_SRC))
	@ld.lld -m elf_x86_64 -pie --script $(OO)/link.x --eh-frame-hdr --wrap=malloc --wrap=calloc --wrap=realloc --wrap=free \
	  -Map=$(PS4)/avatar.map -L$(OO)/lib $^ $(PS4_LIBS) $(OO)/lib/crt1.o -o $@

$(ROOT)/eboot.bin: $(PS4)/avatar.elf
	@mkdir -p $(@D)
	$(OOBIN)/create-fself -in=$< -out=$(PS4)/avatar.oelf --eboot $@ --sdkver $(SDK) --paid 0x3800000000000011 --authinfo $(AUTHINFO)
# The system version the program says it was built for: 4.50, like other homebrew.
SDK      := 0x4508101
AUTHINFO := 000000000000000000000000001C004000FF000000000080000000000000000000000000000000000000008000400040000000000000008000000000000000080040FFFF000000F000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000

$(HOST)/art: $(call obj,$(HOST),$(CORE) $(UI) src/ui/assets.S tools/art.cpp) $(LIBS_H)
	@$(HCXX) $^ -o $@ -lpthread -lm
$(ROOT)/sce_sys/icon0.png: $(HOST)/art
	@mkdir -p $(@D)
	$(HOST)/art $(@D)

PKGTOOL := LD_LIBRARY_PATH=$(abspath $(TP)/openssl11) $(OOBIN)/PkgTool.Core
SFO = @$(PKGTOOL) >/dev/null sfo_setentry $@
$(ROOT)/sce_sys/param.sfo: Makefile
	@mkdir -p $(@D) && rm -f $@
	@$(PKGTOOL) sfo_new $@
	$(SFO) APP_TYPE --type Integer --maxsize 4 --value 1
	$(SFO) APP_VER --type Utf8 --maxsize 8 --value '$(VERSION)'
	$(SFO) ATTRIBUTE --type Integer --maxsize 4 --value 32
	$(SFO) CATEGORY --type Utf8 --maxsize 4 --value 'gde'
	$(SFO) CONTENT_ID --type Utf8 --maxsize 48 --value '$(CONTENT_ID)'
	$(SFO) DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(SFO) SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(SFO) TITLE --type Utf8 --maxsize 128 --value '$(TITLE)'
	$(SFO) TITLE_ID --type Utf8 --maxsize 12 --value '$(TITLE_ID)'
	$(SFO) VERSION --type Utf8 --maxsize 8 --value '$(VERSION)'

PKG_FILES := eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo sce_sys/icon0.png sce_sys/pic1.png \
             sce_module/libc.prx sce_module/libSceFios2.prx
pkg: $(PKG)
$(PKG): $(ROOT)/eboot.bin $(ROOT)/sce_sys/param.sfo $(ROOT)/sce_sys/icon0.png
	@mkdir -p $(ROOT)/sce_module $(ROOT)/sce_sys/about
	@cp $(TP)/modules/libc.prx $(TP)/modules/libSceFios2.prx $(ROOT)/sce_module/
	@cp $(TP)/modules/right.sprx $(ROOT)/sce_sys/about/
	@python3 tools/check_programs.py $(addprefix $(ROOT)/,$(filter %.bin %.prx %.sprx,$(PKG_FILES)))
	cd $(ROOT) && $(OOBIN)/create-gp4 -out pkg.gp4 --content-id=$(CONTENT_ID) --files "$(PKG_FILES)"
	cd $(ROOT) && $(PKGTOOL) pkg_build pkg.gp4 .
	mv $(ROOT)/$(CONTENT_ID).pkg $@
	@ls -l $@

clean:
	rm -rf $(BUILD)



-include $(shell find $(BUILD) -name "*.d" 2>/dev/null)
