#---------------------------------------------------------------------------------
.DEFAULT_GOAL := all
.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

TARGET      := gh-app-store
BUILD       := build
SOURCES     := source
DATA        := data
INCLUDES    := include
empty :=
space := $(empty) $(empty)
escape = $(subst $(space),\$(space),$(1))

APP_TITLE       := GitHub App Store
APP_DESCRIPTION := Browse and install Nintendo 3DS homebrew releases
APP_AUTHOR      := GitHub App Store contributors

ARCH := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS   := -g -Wall -Wextra -O2 -mword-relocations -ffunction-sections $(ARCH)
CFLAGS   += $(INCLUDE) -D__3DS__
CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++11
LDFLAGS  = -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)
LIBS     := -lcitro2d -lcitro3d -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lpng -lz -lctru -lm
LIBDIRS  := $(CTRULIB) $(PORTLIBS)

ifeq ($(OS),Windows_NT)
MAKEROM ?= $(DEVKITPRO)/tools/makerom/makerom.exe
BANNERTOOL ?= $(DEVKITPRO)/tools/bannertool/windows-x86_64/bannertool.exe
else
MAKEROM ?= makerom
BANNERTOOL ?= $(DEVKITPRO)/tools/bannertool/linux-x86_64/bannertool
endif

ifeq ($(MAKELEVEL),0)

export OUTPUT := $(call escape,$(CURDIR)/$(TARGET))
export VPATH := $(foreach dir,$(SOURCES),$(call escape,$(CURDIR)/$(dir))) \
                $(foreach dir,$(DATA),$(call escape,$(CURDIR)/$(dir)))
export DEPSDIR := $(CURDIR)/$(BUILD)

CFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
BINFILES := $(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

ifeq ($(strip $(CPPFILES)),)
export LD := $(CC)
else
export LD := $(CXX)
endif

export OFILES_SOURCES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
export OFILES_BIN := $(addsuffix .o,$(BINFILES))
export OFILES := $(OFILES_BIN) $(OFILES_SOURCES)
export INCLUDE := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                  $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                  -I$(CURDIR)/$(BUILD)
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)
export _3DSXDEPS := $(if $(NO_SMDH),,$(OUTPUT).smdh)

.PHONY: all cia clean
all: $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f ../Makefile

cia: $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f ../Makefile cia

$(BUILD):
	@mkdir -p $@

clean:
	@rm -rf $(BUILD) $(TARGET).3dsx $(TARGET).cia $(OUTPUT).smdh $(TARGET).elf

else

OUTPUT := ../$(TARGET)
DEPSDIR := .
VPATH := ../source
INCLUDE := -I../include -I$(CTRULIB)/include
CFLAGS := -g -Wall -Wextra -O2 -mword-relocations -ffunction-sections $(ARCH) -I../include -I$(CTRULIB)/include -I$(PORTLIBS)/include -I.
CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++11
APP_ICON := ../assets/icon.png
_3DSXDEPS := $(if $(NO_SMDH),,$(OUTPUT).smdh)
.DEFAULT_GOAL := $(OUTPUT).3dsx

$(OUTPUT).3dsx: $(OUTPUT).elf $(_3DSXDEPS)
$(OUTPUT).elf: $(OFILES)

.PHONY: cia
cia: $(OUTPUT).cia

$(TARGET).bnr: ../assets/banner.cgfx ../assets/silence.wav
	$(BANNERTOOL) makebanner -ci ../assets/banner.cgfx -a ../assets/silence.wav -o "$@"

$(OUTPUT).cia: $(OUTPUT).elf $(OUTPUT).smdh $(TARGET).bnr ../app/build-cia.rsf
	$(MAKEROM) -f cia -target t -exefslogo -o "$@" -elf "$(OUTPUT).elf" \
		-rsf ../app/build-cia.rsf -banner "$(TARGET).bnr" -icon "$(OUTPUT).smdh"

-include $(DEPSDIR)/*.d

endif
