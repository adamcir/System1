ARCH ?= i386

ROOT := ../..
USERLAND := ../userland
LIBDIR := $(USERLAND)/build/$(ARCH)

BUILD := $(ROOT)/build/custom/$(ARCH)
OUTPUT := $(ROOT)/build/artifacts/custom/$(ARCH)

CC := gcc
LD := ld

ifeq ($(ARCH),x86_64)
    ARCH_FLAGS := -m64 -mno-red-zone -mgeneral-regs-only
    LD_ARCH := elf_x86_64
    SPRG_ARCH := 2
else ifeq ($(ARCH),i386)
    ARCH_FLAGS := -m32 -mno-sse -mno-mmx
    LD_ARCH := elf_i386
    SPRG_ARCH := 1
else
    $(error Unsupported architecture: $(ARCH))
endif

CFLAGS := -ffreestanding -fno-pic -fno-pie \
          -fno-stack-protector -nostdlib -nostdinc \
          -fno-asynchronous-unwind-tables \
          -fno-unwind-tables -Os -Wall -Wextra \
          -I$(ROOT)/include $(ARCH_FLAGS)

LINKER := $(USERLAND)/linker.sprg.v2.ld

LIBS := $(LIBDIR)/crt0.o \
        $(LIBDIR)/unistd.o \
        $(LIBDIR)/syscall.o \
        $(LIBDIR)/errno.o \
        $(LIBDIR)/libscurses.a

SOURCES := $(wildcard *.c)
PROGRAMS := $(patsubst %.c,$(OUTPUT)/%.prg,$(SOURCES))

.PHONY: all libs clean

all: $(PROGRAMS)

libs:
	$(MAKE) -C $(USERLAND) ARCH=$(ARCH) \
	    build/$(ARCH)/crt0.o \
	    build/$(ARCH)/unistd.o \
	    build/$(ARCH)/syscall.o \
	    build/$(ARCH)/errno.o \
	    build/$(ARCH)/libscurses.a

$(BUILD) $(OUTPUT):
	mkdir -p $@

$(BUILD)/%.o: %.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUTPUT)/%.prg: $(BUILD)/%.o $(LINKER) libs | $(OUTPUT)
	$(LD) -m $(LD_ARCH) \
	    --defsym=__sprg_arch=$(SPRG_ARCH) \
	    -T $(LINKER) --oformat=binary \
	    -o $@ $< $(LIBS)

clean:
	rm -rf $(BUILD) $(OUTPUT)
	
