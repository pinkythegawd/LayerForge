#---------------------------------------------------------------------------------
# LayerForge - Luma3DS LayeredFS Mod Manager
# Copyright (c) 2024 MikePinku - MIT License
#
# Builds both output formats with devkitARM:
#   make          -> LayerForge.3dsx  (Homebrew Launcher)
#   make cia      -> LayerForge.cia   (Home Menu installable)
#   make all      -> both
#   make clean
#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR  ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

#---------------------------------------------------------------------------------
# TARGET is the name of the output
# BUILD   : directory where object files & intermediate files are placed
# SOURCES : list of directories containing source code
# DATA    : list of directories containing data files
# INCLUDES: list of directories containing header files
#---------------------------------------------------------------------------------
TARGET      := LayerForge
BUILD       := build
SOURCES     := source
DATA        := data
INCLUDES    := include
ICON        := meta/icon.png
BANNER      := meta/banner.png
AUDIO       := meta/audio.wav
RSF         := meta/cia.rsf

#---------------------------------------------------------------------------------
# Application metadata (feeds smdhtool / makerom below)
#---------------------------------------------------------------------------------
APP_TITLE           := LayerForge
APP_DESCRIPTION     := Luma3DS LayeredFS Mod Manager
APP_AUTHOR          := MikePinku
APP_PRODUCT_CODE    := LFR-V-USA
APP_UNIQUE_ID       := 0x0404f
APP_VERSION_MAJOR   := 1
APP_VERSION_MINOR   := 0
APP_VERSION_MICRO   := 0
APP_VERSION         := $(APP_VERSION_MAJOR).$(APP_VERSION_MINOR).$(APP_VERSION_MICRO)

#---------------------------------------------------------------------------------
# options for code generation
#---------------------------------------------------------------------------------
ARCH    :=  -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

COMMON      :=  -O2 -Wall -Wextra -mword-relocations -ffunction-sections $(ARCH)
CFLAGS      :=  -g $(COMMON) $(INCLUDE) -D__3DS__ -std=gnu99
CXXFLAGS    :=  $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++17
ASFLAGS     :=  -g $(ARCH)
LDFLAGS     =   -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

#---------------------------------------------------------------------------------
# Libraries needed to link into the executable.
#---------------------------------------------------------------------------------
LIBS    :=  -lcitro2d -lcitro3d -lctru -lm

#---------------------------------------------------------------------------------
# list of directories containing libraries, this must be the top level
# containing include and lib
#---------------------------------------------------------------------------------
LIBDIRS :=  $(CTRULIB)

#---------------------------------------------------------------------------------
# no real need to edit anything past this point unless you need to add
# additional rules for different file extensions
#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT   :=  $(CURDIR)/$(TARGET)
export TOPDIR   :=  $(CURDIR)

export VPATH    :=  $(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
                    $(foreach dir,$(DATA),$(CURDIR)/$(dir))

export DEPSDIR  :=  $(CURDIR)/$(BUILD)

CFILES      :=  $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES    :=  $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES      :=  $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
BINFILES    :=  $(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

#---------------------------------------------------------------------------------
# use CXX for linking C++ projects, CC for standard C
#---------------------------------------------------------------------------------
ifeq ($(strip $(CPPFILES)),)
	export LD   :=  $(CC)
else
	export LD   :=  $(CXX)
endif

export OFILES_BIN    :=  $(addsuffix .o,$(BINFILES))
export OFILES_SOURCES :=  $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
export OFILES        :=  $(OFILES_BIN) $(OFILES_SOURCES)
export HFILES        :=  $(addsuffix .h,$(subst .,_,$(BINFILES)))

export INCLUDE      :=  $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                        $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                        -I$(CURDIR)/$(BUILD)

export LIBPATHS     :=  $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

export APP_ICON     :=  $(TOPDIR)/$(ICON)
export _3DSXFLAGS   +=  --smdh=$(CURDIR)/$(BUILD)/$(TARGET).smdh

.PHONY: all clean 3dsx cia

# The 3dsx and cia recursions share one BUILD directory (objects, .smdh, .elf),
# so they must never run concurrently, even under `make -j`.
.NOTPARALLEL:

#---------------------------------------------------------------------------------
all: 3dsx cia

#---------------------------------------------------------------------------------
3dsx: $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile 3dsx

#---------------------------------------------------------------------------------
cia: $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile cia

#---------------------------------------------------------------------------------
$(BUILD):
	@mkdir -p $@

#---------------------------------------------------------------------------------
clean:
	@echo clean ...
	@rm -fr $(BUILD)

#---------------------------------------------------------------------------------
else

DEPENDS  :=  $(OFILES:.o=.d)

APP_ICON :=  $(TOPDIR)/$(ICON)

#---------------------------------------------------------------------------------
# main targets
#---------------------------------------------------------------------------------

# NOTE: this second-pass make runs with -C $(BUILD), so CURDIR points at the
# build directory here: every repo-relative path must use TOPDIR instead.
$(OUTPUT).3dsx  :  $(OUTPUT).elf $(TOPDIR)/$(BUILD)/$(TARGET).smdh
	@3dsxtool $< $@ $(_3DSXFLAGS)
	@echo built ... $(notdir $@)

$(TOPDIR)/$(BUILD)/$(TARGET).smdh  :  $(APP_ICON)
	@smdhtool --create "$(APP_TITLE)" "$(APP_DESCRIPTION)" "$(APP_AUTHOR)" $(APP_ICON) $@
	@echo built ... $(notdir $@)

$(OUTPUT).elf   :  $(OFILES)

#---------------------------------------------------------------------------------
# CIA target: bannertool packs banner.png + audio.wav into banner.bnr, the icon
# PNG becomes an SMDH, and makerom wraps the ELF into a Home Menu installable
# .cia using meta/cia.rsf.
#---------------------------------------------------------------------------------
$(TOPDIR)/$(BUILD)/banner.bnr  :  $(TOPDIR)/$(BANNER) $(TOPDIR)/$(AUDIO)
	@bannertool makebanner -i "$(TOPDIR)/$(BANNER)" -a "$(TOPDIR)/$(AUDIO)" -o $@ > /dev/null
	@echo built ... $(notdir $@)

$(TOPDIR)/$(BUILD)/icon.icn  :  $(APP_ICON)
	@bannertool makesmdh -s "$(APP_TITLE)" -l "$(APP_DESCRIPTION)" -p "$(APP_AUTHOR)" -i "$(APP_ICON)" -o $@ > /dev/null
	@echo built ... $(notdir $@)

$(OUTPUT).cia   :  $(OUTPUT).elf $(TOPDIR)/$(BUILD)/banner.bnr $(TOPDIR)/$(BUILD)/icon.icn $(TOPDIR)/$(RSF)
	@makerom -f cia -o $@ -DAPP_ENCRYPTED=false \
		-rsf $(TOPDIR)/$(RSF) -target t -exefslogo \
		-elf $(OUTPUT).elf \
		-icon $(TOPDIR)/$(BUILD)/icon.icn \
		-banner $(TOPDIR)/$(BUILD)/banner.bnr \
		-DAPP_TITLE="$(APP_TITLE)" -DAPP_DESCRIPTION="$(APP_DESCRIPTION)" \
		-DAPP_PRODUCT_CODE="$(APP_PRODUCT_CODE)" -DAPP_UNIQUE_ID="$(APP_UNIQUE_ID)" \
		-DAPP_SYSTEM_MODE="64MB" -DAPP_SYSTEM_MODE_EXT="Legacy" \
		-major "$(APP_VERSION_MAJOR)" -minor "$(APP_VERSION_MINOR)" -micro "$(APP_VERSION_MICRO)"
	@echo built ... $(notdir $@)

3dsx: $(OUTPUT).3dsx

cia: $(OUTPUT).cia

#---------------------------------------------------------------------------------
# rule for binary data files. The r68 devkitARM rules no longer ship the
# bin2o macro, so embed raw binaries here with bin2s (symbols: <name>[],
# <name>_end, <name>_size; "icons.bin" -> icons_bin / icons_bin_size).
#---------------------------------------------------------------------------------
define bin2o
	@bin2s $< | $(AS) -o $@
endef

%.bin.o	%_bin.h :	%.bin
	@echo $(notdir $<)
	@$(bin2o)

-include $(DEPSDIR)/*.d

#---------------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------------
