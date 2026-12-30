# Spotify MRE client - built with the verified local MRE SDK.
GCC      = arm-none-eabi-gcc
GPP      = arm-none-eabi-g++
OBJCOPY  = arm-none-eabi-objcopy
PYTHON  ?= python3

MRE_SDK ?= /home/dhiraj/vxp/MyApp/sdk
APP_NAME = Spotify
OBJ_DIR  = build
IMSI     = $(shell $(PYTHON) -c 'import json; print(json.load(open("manifest.json"))["imsi"])')

INCLUDES = -I src -isystem src/include -I "$(MRE_SDK)/include"
DEFINES  = -D _MINIGUI_LIB_ -D _USE_MINIGUIENTRY -D _NOUNIX_ -D _FOR_WNC \
           -D __MRE_SDK__ -D __MRE_VENUS_NORMAL__ -D __MMI_MAINLCD_240X320__ \
           -D MRE -D GCC -D __MRE_COMPILER_GCC__

SHARED_PARAM = -c -fpic -march=armv5te -fvisibility=hidden -Os \
               -mlittle-endian $(INCLUDES) $(DEFINES) \
               -fdata-sections -ffunction-sections
GCC_PARAM = $(SHARED_PARAM) -Wno-return-mismatch -Wall
GPP_PARAM = $(SHARED_PARAM) -fno-threadsafe-statics -fno-exceptions

LINK_LIB   = -lstdc++ $(MRE_SDK)/lib/*.a
LINK_PARAM = -fno-threadsafe-statics -Wl,--gc-sections -fpic \
             -fpcc-struct-return --disable-libstdcxx-verbose -pie -lm \
             -T "$(MRE_SDK)/scat.ld"

C_SRCS   = $(wildcard src/*.c)
CPP_SRCS = $(wildcard src/*.cpp)
OBJS     = $(patsubst %.c,$(OBJ_DIR)/%.o,$(C_SRCS)) \
           $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(CPP_SRCS))

.PHONY: all clean check release

all: $(OBJ_DIR) $(APP_NAME).vxp

release:
	$(MAKE) clean
	$(MAKE) REL=1

$(OBJ_DIR):
	mkdir -p $(OBJ_DIR)

$(OBJ_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(GCC) $(GCC_PARAM) -c $< -o $@

$(OBJ_DIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(GPP) $(GPP_PARAM) -c $< -o $@

$(OBJ_DIR)/$(APP_NAME).axf: $(OBJS)
	$(GCC) -o $@ $^ $(LINK_LIB) $(LINK_PARAM)

$(OBJ_DIR)/$(APP_NAME).vxp: $(OBJ_DIR)/$(APP_NAME).axf $(MRE_SDK)/resource.bin
	$(OBJCOPY) -I elf32-little --add-section .vm_res=$(MRE_SDK)/resource.bin $< $@
	$(PYTHON) tools/strip_arm_exidx_phdr.py $@

$(APP_NAME).vxp: $(OBJ_DIR)/$(APP_NAME).vxp manifest.json
	$(PYTHON) $(MRE_SDK)/build.py $< $@
	$(PYTHON) tools/patch_vxp_imsi.py --no-backup $(IMSI) $@
	$(PYTHON) tools/check_vxp.py $@

check: $(APP_NAME).vxp
	$(PYTHON) tools/check_vxp.py $(APP_NAME).vxp

clean:
	rm -rf $(OBJ_DIR)
	rm -f $(APP_NAME).vxp
