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

SUITES := decoding editing textures storing listing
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
test: $(addprefix test-,$(SUITES)) test-ui

clean:
	rm -rf $(BUILD)

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)
