.SUFFIXES:

ifeq ($(strip $(DEVKITPRO)),)
$(error Please set DEVKITPRO to the devkitPro installation directory)
endif
ifeq ($(strip $(DEVKITARM)),)
$(error Please set DEVKITARM to $(DEVKITPRO)/devkitARM)
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

TARGET := llmpsp
BUILD := build
SOURCES := source
INCLUDES := . ../include
CORE_SOURCES := $(addprefix $(CURDIR)/../src/,\
                falcon_h1.c falcon_tokenizer.c falcon_sampler.c \
                falcon_q4_psp.c falcon_prefetch_psp.c)
CORE_OBJECTS := $(addprefix core_,$(notdir $(CORE_SOURCES:.c=.o)))

ARCH := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS := -g -Wall -Wextra -Werror -O2 -mword-relocations \
          -ffunction-sections -fdata-sections -std=c99 -D__3DS__ \
          -DFALCON_NO_PREFETCH
CFLAGS += $(ARCH) -I$(TOPDIR) -I$(TOPDIR)/../include \
          -I$(DEVKITPRO)/libctru/include
CXXFLAGS := $(CFLAGS)
ASFLAGS := $(ARCH)
LDFLAGS := -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(TARGET).map
LIBS := -lctru -lm
LIBDIRS := $(CTRULIB)

APP_TITLE := LLMPSP
APP_DESCRIPTION := Falcon-H1 Tiny 90M language model for Nintendo 3DS
APP_AUTHOR := thatblend
ICON := icon.png

.PHONY: all clean
ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT := $(CURDIR)/$(TARGET)
export TOPDIR := $(CURDIR)
export VPATH := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR := $(CURDIR)/$(BUILD)

CFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))

ifeq ($(strip $(CPPFILES)),)
export LD := $(CC)
else
export LD := $(CXX)
endif

export OFILES_SOURCES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) \
                         $(SFILES:.s=.o) $(CORE_OBJECTS)
export OFILES := $(OFILES_SOURCES)
export INCLUDE := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                  $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                  -I$(CURDIR)/$(BUILD)
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)
export _3DSXDEPS := $(OUTPUT).smdh
export APP_ICON := $(CURDIR)/$(ICON)
export _3DSXFLAGS += --smdh=$(CURDIR)/$(TARGET).smdh

all: $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

$(BUILD):
	@mkdir -p $@

clean:
	@echo clean ...
	@rm -rf $(BUILD) $(TARGET).3dsx $(TARGET).smdh $(TARGET).elf \
	       $(TARGET).map $(TARGET).lst

else

$(OUTPUT).3dsx: $(OUTPUT).elf $(_3DSXDEPS)
$(OUTPUT).elf: $(OFILES)

core_%.o: $(TOPDIR)/../src/%.c
	$(CC) $(CFLAGS) $(INCLUDE) -MMD -MP \
	      -MF $(DEPSDIR)/$*.d -c $< -o $@

-include $(DEPSDIR)/*.d

endif
