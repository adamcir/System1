I386_CC      ?= $(shell command -v i686-elf-gcc 2>/dev/null || command -v i686-linux-gnu-gcc 2>/dev/null || command -v gcc 2>/dev/null)
I386_LD      ?= $(shell command -v i686-elf-ld 2>/dev/null || command -v i686-linux-gnu-ld 2>/dev/null || command -v ld 2>/dev/null)
I386_OBJCOPY ?= $(shell command -v i686-elf-objcopy 2>/dev/null || command -v i686-linux-gnu-objcopy 2>/dev/null || command -v objcopy 2>/dev/null)
X64_OBJCOPY  ?= $(shell command -v x86_64-elf-objcopy 2>/dev/null || command -v x86_64-linux-gnu-objcopy 2>/dev/null || command -v objcopy 2>/dev/null)
X64_CC       ?= $(shell command -v x86_64-elf-gcc 2>/dev/null || command -v x86_64-linux-gnu-gcc 2>/dev/null || command -v gcc 2>/dev/null)
X64_LD       ?= $(shell command -v x86_64-elf-ld 2>/dev/null || command -v x86_64-linux-gnu-ld 2>/dev/null || command -v ld 2>/dev/null)
WITH_SMU ?= 1
WITH_INIT ?= 1
WITH_TESTS ?= 0
SPRG_VERSION ?= 2
FLOPPY_SWAP_KIB ?= 0
PANIC_TEST ?= 0
ifeq ($(PANIC_TEST),1)
IMAGE_SUFFIX := -panic
else
IMAGE_SUFFIX :=
endif
USERLAND_TARGETS := $(if $(filter 1,$(WITH_SMU)),smu) $(if $(filter 1,$(WITH_INIT)),sinit) $(if $(filter 1,$(WITH_TESTS)),process-check) $(if $(filter 1,$(PANIC_TEST)),bomb)
USERLAND_STAGE_ENV := SPRG_VERSION=$(SPRG_VERSION) WITH_SMU=$(WITH_SMU) WITH_INIT=$(WITH_INIT) WITH_TESTS=$(WITH_TESTS) PANIC_TEST=$(PANIC_TEST)

QEMU32       ?= qemu-system-i386 -m 32M
QEMU64       ?= qemu-system-x86_64 -m 64M
QEMUFLP      ?= qemu-system-i386 -m 8M
QEMU_AUDIO_BACKEND ?= pa
QEMU_AUDIO_ARGS ?= -audiodev $(QEMU_AUDIO_BACKEND),id=pcspk -machine pcspk-audiodev=pcspk

BUILD_DIR := build
BUILD_OBJ := $(BUILD_DIR)/obj
BUILD_OUT := $(BUILD_DIR)/artifacts
IMAGE_OUT_DIR := $(BUILD_OUT)/images
MEDIA_DIR ?= media
MEDIA_OUT := $(BUILD_OUT)/media
MEDIA_DISK_MIB ?= 32
MEDIA_IDE_ARGS = -drive file=$(MEDIA_OUT)/disk.img,format=raw,if=ide,index=0 -drive file=$(MEDIA_OUT)/cd.iso,format=raw,if=ide,index=3,media=cdrom,readonly=on
MEDIA_FLOPPY_ARG = -drive file=$(MEDIA_OUT)/floppy.img,format=raw,if=floppy,index=
I386_OUT_DIR := $(BUILD_OUT)/i386
X64_OUT_DIR := $(BUILD_OUT)/x86_64
FLP_OUT_DIR := $(BUILD_OUT)/i386-floppy

CFLAGS_COMMON := -ffreestanding -fno-pic -fno-stack-protector -nostdlib -nostdinc -Wall -Wextra -MMD -MP

KERNEL_SRC := src/kernel
KDIR_I386 := $(KERNEL_SRC)/arch/i386
KDIR_X64  := $(KERNEL_SRC)/arch/x86_64
KDIR_FLP  := $(KERNEL_SRC)/arch/i386-floppy
COMMON_MODULE_DIR := $(KERNEL_SRC)/core
PC_DRIVER_DIR := $(KERNEL_SRC)/drivers/pc
PC_DRIVER_SRCS := $(wildcard $(PC_DRIVER_DIR)/*.c)
FLP_PC_DRIVER_SRCS := $(filter-out $(PC_DRIVER_DIR)/vga_display.c $(PC_DRIVER_DIR)/vga_text.c,$(PC_DRIVER_SRCS))

# x86 CPU/MMU implementation shared by PC i386, floppy and x86_64.
X86_ARCH_DIR := $(KERNEL_SRC)/arch/x86
X86_ARCH_SRCS := $(wildcard $(X86_ARCH_DIR)/*.c)
PC_DRIVER_INCLUDES := -I$(PC_DRIVER_DIR)

MODULES ?= $(sort $(notdir $(wildcard $(COMMON_MODULE_DIR)/*)))

MB2_SRC      := src/boot/multiboot2_header.S
ENTRY32_SRC  := $(KDIR_I386)/entry.S
ENTRY64_SRC  := $(KDIR_X64)/entry.S
ENTRYFLP_SRC := $(KDIR_FLP)/entry.S
ISR32_SRC    := $(KDIR_I386)/isr.S
ISR64_SRC    := $(KDIR_X64)/isr.S
ISRFLP_SRC   := $(ISR32_SRC)
USERMODE32_SRC  := $(KDIR_I386)/usermode.S
USERMODE64_SRC  := $(KDIR_X64)/usermode.S
USERMODEFLP_SRC := $(USERMODE32_SRC)
LDS32        := tools/linker/linker.i386.ld
LDS64        := tools/linker/linker.x86_64.ld
LDSFLP       := tools/linker/linker.floppy.i386.ld

KERNEL32_SKRN  := $(I386_OUT_DIR)/kernel.skr
KERNEL64_SKRN  := $(X64_OUT_DIR)/kernel.skr
KERNELFLP_SKRN := $(FLP_OUT_DIR)/kernel.skr

SMOD_DRIVERS := com1 cmos picpit vga ps2 fdc ata
SMOD_I386_OBJS := $(addprefix $(BUILD_OBJ)/smod/i386/,$(addsuffix .o,$(SMOD_DRIVERS)))
SMOD_X64_OBJS := $(addprefix $(BUILD_OBJ)/smod/x86_64/,$(addsuffix .o,$(SMOD_DRIVERS)))
SMOD_I386_FILES := $(addprefix $(BUILD_OUT)/modules/i386/,$(addsuffix .mod,$(SMOD_DRIVERS)))
SMOD_X64_FILES := $(addprefix $(BUILD_OUT)/modules/x86_64/,$(addsuffix .mod,$(SMOD_DRIVERS)))
FLOPPY_EARLY_SMODS := $(addprefix $(BUILD_OUT)/modules/i386/,$(addsuffix .mod,com1 cmos picpit ps2 fdc))

SLB_SOURCES := $(shell find src/boot/slb -type f)
ISO32 := $(IMAGE_OUT_DIR)/system1-iso-32$(IMAGE_SUFFIX).iso
ISO64 := $(IMAGE_OUT_DIR)/system1-iso-x86_64$(IMAGE_SUFFIX).iso
IMG32 := $(IMAGE_OUT_DIR)/system1-img-32$(IMAGE_SUFFIX).img

COMMON_MODULE_INCLUDES := $(foreach m,$(MODULES),-I$(COMMON_MODULE_DIR)/$(m))
I386_MODULE_INCLUDES := $(foreach m,$(MODULES),-I$(KDIR_I386)/modules/$(m))
X64_MODULE_INCLUDES := $(foreach m,$(MODULES),-I$(KDIR_X64)/modules/$(m))
FLP_MODULE_INCLUDES := $(foreach m,$(MODULES),-I$(KDIR_FLP)/modules/$(m))

I386_INCLUDES := -Iinclude $(PC_DRIVER_INCLUDES) $(COMMON_MODULE_INCLUDES) $(I386_MODULE_INCLUDES)
X64_INCLUDES := -Iinclude $(PC_DRIVER_INCLUDES) $(COMMON_MODULE_INCLUDES) $(X64_MODULE_INCLUDES)
FLP_INCLUDES := -DSYSTEM1_FLOPPY_BOOT -Iinclude $(PC_DRIVER_INCLUDES) $(COMMON_MODULE_INCLUDES) $(FLP_MODULE_INCLUDES)

define module_wrapper_src
$(if $(wildcard $(1)/modules/$(2)/$(2).c),$(1)/modules/$(2)/$(2).c,$(COMMON_MODULE_DIR)/$(2)/$(2).c)
endef

define module_core_src
$(wildcard \
$(COMMON_MODULE_DIR)/$(1)/*_core.c \
$(COMMON_MODULE_DIR)/$(1)/*-core.c \
$(COMMON_MODULE_DIR)/$(1)/*_common.c)
endef

define module_all_srcs
$(foreach m,$(MODULES),$(call module_wrapper_src,$(1),$(m)) $(call module_core_src,$(m)))
endef

I386_MODULE_SRCS := $(call module_all_srcs,$(KDIR_I386)) $(PC_DRIVER_SRCS) $(X86_ARCH_SRCS)
X64_MODULE_SRCS := $(call module_all_srcs,$(KDIR_X64)) $(PC_DRIVER_SRCS) $(X86_ARCH_SRCS)
FLP_MODULE_SRCS := $(filter-out $(KDIR_FLP)/modules/usermode/usermode.c,$(call module_all_srcs,$(KDIR_FLP))) $(KDIR_I386)/modules/usermode/usermode.c $(FLP_PC_DRIVER_SRCS) $(X86_ARCH_SRCS)

I386_MODULE_OBJS := $(patsubst %.c,$(BUILD_OBJ)/i386/%.o,$(I386_MODULE_SRCS))
X64_MODULE_OBJS  := $(patsubst %.c,$(BUILD_OBJ)/x86_64/%.o,$(X64_MODULE_SRCS))
FLP_MODULE_OBJS  := $(patsubst %.c,$(BUILD_OBJ)/i386-floppy/%.o,$(FLP_MODULE_SRCS))
BOOT_OBJS := $(addprefix $(BUILD_OBJ)/, \
	mb2_32.o entry_i386.o isr_i386.o usermode_i386.o kernel_i386.o \
	mb2_64.o entry_x64.o isr_x64.o usermode_x64.o kernel_x64.o \
	entry_floppy_i386.o isr_floppy_i386.o usermode_floppy_i386.o kernel_i386_floppy.o floppy_early_smod.o)
COMPILE_OBJS := $(I386_MODULE_OBJS) $(X64_MODULE_OBJS) $(FLP_MODULE_OBJS) \
	$(SMOD_I386_OBJS) $(SMOD_X64_OBJS) $(BOOT_OBJS)

.PHONY: check-modularity smod-32 smod-64 smod-check all help user-programs modules-32 modules-64 modules-img-32 iso-32 iso-64 iso-x86_64 floppy-kernel32 img-32 run-32 run-64 run-x86_64 run-img-32 clean

all: iso-32 iso-64 img-32 media

$(SMOD_I386_OBJS): $(BUILD_OBJ)/smod/i386/%.o: src/modules/pc/%.c | $(BUILD_OBJ)
	mkdir -p $(dir $@)
	$(I386_CC) $(CFLAGS_COMMON) -Iinclude -Isrc/kernel/core/interrupts -Isrc/kernel/core/input -Isrc/kernel/core/tty -Isrc/kernel/core/fs -Isrc/kernel/drivers/pc -m32 -O2 -fpie -ffunction-sections -fno-builtin -fno-asynchronous-unwind-tables -c $< -o $@

$(SMOD_X64_OBJS): $(BUILD_OBJ)/smod/x86_64/%.o: src/modules/pc/%.c | $(BUILD_OBJ)
	mkdir -p $(dir $@)
	$(X64_CC) $(CFLAGS_COMMON) -Iinclude -Isrc/kernel/core/interrupts -Isrc/kernel/core/input -Isrc/kernel/core/tty -Isrc/kernel/core/fs -Isrc/kernel/drivers/pc -m64 -mno-red-zone -mgeneral-regs-only -O2 -fpie -ffunction-sections -fno-builtin -fno-asynchronous-unwind-tables -c $< -o $@

# GNU tools use ELF objects internally. Linked images are temporary and
# removed even on failure; only native SMOD containers are artifacts.
$(BUILD_OUT)/modules/i386/%.mod: $(BUILD_OBJ)/smod/i386/%.o tools/linker/linker.smod.ld tools/mksmod.py
	mkdir -p $(dir $@)
	@set -e; tmp=$$(mktemp -d); trap 'rm -rf "$$tmp"' EXIT; \
	$(I386_LD) -m elf_i386 -nostdlib -T tools/linker/linker.smod.ld -o "$$tmp/link" $<; \
	$(I386_OBJCOPY) -O binary "$$tmp/link" "$$tmp/image"; \
	python3 tools/mksmod.py pack --arch i386 --elf "$$tmp/link" "$$tmp/image" "$$tmp/module"; \
	python3 tools/mksmod.py check --arch i386 "$$tmp/module"; \
	mv "$$tmp/module" $@

$(BUILD_OUT)/modules/x86_64/%.mod: $(BUILD_OBJ)/smod/x86_64/%.o tools/linker/linker.smod.ld tools/mksmod.py
	mkdir -p $(dir $@)
	@set -e; tmp=$$(mktemp -d); trap 'rm -rf "$$tmp"' EXIT; \
	$(X64_LD) -m elf_x86_64 -nostdlib -T tools/linker/linker.smod.ld -o "$$tmp/link" $<; \
	$(X64_OBJCOPY) -O binary "$$tmp/link" "$$tmp/image"; \
	python3 tools/mksmod.py pack --arch x86_64 --elf "$$tmp/link" "$$tmp/image" "$$tmp/module"; \
	python3 tools/mksmod.py check --arch x86_64 "$$tmp/module"; \
	mv "$$tmp/module" $@

smod-32: $(SMOD_I386_FILES)
smod-64: $(SMOD_X64_FILES)
smod-check: smod-32 smod-64
	python3 -m unittest discover -s tools/tests -p 'test_smod.py'

check-modularity:
	python3 -m unittest discover -s tools/tests -p 'test_driver_boundaries.py'


help:
	@echo "Targets:"
	@echo "  iso-32            Build i386 SLB ISO ($(ISO32))"
	@echo "  iso-64            Build x86_64 SLB ISO ($(ISO64))"
	@echo "  img-32            Build i386 floppy image ($(IMG32))"
	@echo "  PANIC_TEST=1      Build/run separate intentional PID 1 panic images"
	@echo "  media             Package media/disk, media/cd and media/floppy"
	@echo "  demos              Build optional FAT12 demo floppy for both architectures"
	@echo "  run                Run i386 ISO with custom media"
	@echo "  run-32            Run i386 ISO in QEMU"
	@echo "  run-64            Run x86_64 ISO in QEMU"
	@echo "  run-img-32        Run floppy image in QEMU"

	@echo "  modules-32      Build i386 module objects"
	@echo "  modules-64    Build x86_64 module objects"
	@echo "  modules-img-32 Build i386-floppy module objects"
	@echo "  smod-32 / smod-64   Build native System Modules"
	@echo "  smod-check          Validate native module files and format"
	@echo "  check-modularity    Verify portable kernel source boundaries"
	@echo "  partition-check     Validate MBR partition discovery and bounds"
	@echo "  clean             Remove build directory"
	@echo ""
	@echo "Config:"
	@echo "  MODULES='$(MODULES)'"

$(BUILD_OBJ) $(IMAGE_OUT_DIR) $(I386_OUT_DIR) $(X64_OUT_DIR) $(FLP_OUT_DIR):
	mkdir -p $@

$(BUILD_OBJ)/i386/%.o: %.c | $(BUILD_OBJ)
	mkdir -p $(dir $@)
	$(I386_CC) $(CFLAGS_COMMON) $(I386_INCLUDES) -m32 -fno-pie -mno-sse -mno-mmx -c $< -o $@

$(BUILD_OBJ)/x86_64/%.o: %.c | $(BUILD_OBJ)
	mkdir -p $(dir $@)
	$(X64_CC) $(CFLAGS_COMMON) $(X64_INCLUDES) -m64 -mno-red-zone -mgeneral-regs-only -c $< -o $@

$(BUILD_OBJ)/i386-floppy/%.o: %.c | $(BUILD_OBJ)
	mkdir -p $(dir $@)
	$(I386_CC) $(CFLAGS_COMMON) $(FLP_INCLUDES) -m32 -mno-sse -mno-mmx -Os -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-pie -c $< -o $@

# The two architecture implementations share the process lifecycle.
$(BUILD_OBJ)/i386/src/kernel/arch/i386/modules/usermode/usermode.o \
$(BUILD_OBJ)/i386-floppy/src/kernel/arch/i386/modules/usermode/usermode.o \
$(BUILD_OBJ)/x86_64/src/kernel/arch/x86_64/modules/usermode/usermode.o: src/kernel/core/usermode/usermode_lifecycle.inc

modules-32: $(I386_MODULE_OBJS)

modules-64: $(X64_MODULE_OBJS)

modules-img-32: $(FLP_MODULE_OBJS)

$(BUILD_OBJ)/mb2_32.o: $(MB2_SRC) | $(BUILD_OBJ)
	$(I386_CC) $(CFLAGS_COMMON) $(I386_INCLUDES) -m32 -fno-pie -mno-sse -mno-mmx -c $< -o $@

$(BUILD_OBJ)/entry_i386.o: $(ENTRY32_SRC) | $(BUILD_OBJ)
	$(I386_CC) $(CFLAGS_COMMON) $(I386_INCLUDES) -m32 -fno-pie -mno-sse -mno-mmx -c $< -o $@

$(BUILD_OBJ)/isr_i386.o: $(ISR32_SRC) | $(BUILD_OBJ)
	$(I386_CC) $(CFLAGS_COMMON) $(I386_INCLUDES) -m32 -fno-pie -mno-sse -mno-mmx -c $< -o $@

$(BUILD_OBJ)/kernel_i386.o: $(KDIR_I386)/kernel.c | $(BUILD_OBJ)
	$(I386_CC) $(CFLAGS_COMMON) $(I386_INCLUDES) -m32 -fno-pie -mno-sse -mno-mmx -c $< -o $@

$(BUILD_OBJ)/usermode_x64.o: $(USERMODE64_SRC) | $(BUILD_OBJ)
	$(X64_CC) $(CFLAGS_COMMON) $(X64_INCLUDES) -m64 -mno-red-zone -mgeneral-regs-only -c $< -o $@

$(BUILD_OBJ)/usermode_i386.o: $(USERMODE32_SRC) | $(BUILD_OBJ)
	$(I386_CC) $(CFLAGS_COMMON) $(I386_INCLUDES) -m32 -fno-pie -mno-sse -mno-mmx -c $< -o $@

$(BUILD_OBJ)/mb2_64.o: $(MB2_SRC) | $(BUILD_OBJ)
	$(X64_CC) $(CFLAGS_COMMON) $(X64_INCLUDES) -m64 -mno-red-zone -mgeneral-regs-only -c $< -o $@

$(BUILD_OBJ)/entry_x64.o: $(ENTRY64_SRC) | $(BUILD_OBJ)
	$(X64_CC) $(CFLAGS_COMMON) $(X64_INCLUDES) -m64 -mno-red-zone -mgeneral-regs-only -c $< -o $@

$(BUILD_OBJ)/isr_x64.o: $(ISR64_SRC) | $(BUILD_OBJ)
	$(X64_CC) $(CFLAGS_COMMON) $(X64_INCLUDES) -m64 -mno-red-zone -mgeneral-regs-only -c $< -o $@

$(BUILD_OBJ)/kernel_x64.o: $(KDIR_X64)/kernel.c | $(BUILD_OBJ)
	$(X64_CC) $(CFLAGS_COMMON) $(X64_INCLUDES) -m64 -mno-red-zone -mgeneral-regs-only -c $< -o $@

$(BUILD_OBJ)/entry_floppy_i386.o: $(ENTRYFLP_SRC) | $(BUILD_OBJ)
	$(I386_CC) $(CFLAGS_COMMON) $(FLP_INCLUDES) -m32 -mno-sse -mno-mmx -Os -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-pie -c $< -o $@

$(BUILD_OBJ)/isr_floppy_i386.o: $(ISRFLP_SRC) | $(BUILD_OBJ)
	$(I386_CC) $(CFLAGS_COMMON) $(FLP_INCLUDES) -m32 -mno-sse -mno-mmx -Os -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-pie -c $< -o $@

$(BUILD_OBJ)/floppy_early_smod.o: $(KDIR_FLP)/early_smod.S $(FLOPPY_EARLY_SMODS) | $(BUILD_OBJ)
	$(I386_CC) $(CFLAGS_COMMON) $(FLP_INCLUDES) -m32 -mno-sse -mno-mmx -Os -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-pie -c $< -o $@

$(BUILD_OBJ)/kernel_i386_floppy.o: $(KDIR_FLP)/kernel.c | $(BUILD_OBJ)
	$(I386_CC) $(CFLAGS_COMMON) $(FLP_INCLUDES) -m32 -mno-sse -mno-mmx -Os -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-pie -c $< -o $@

$(BUILD_OBJ)/usermode_floppy_i386.o: $(USERMODEFLP_SRC) | $(BUILD_OBJ)
	$(I386_CC) $(CFLAGS_COMMON) $(FLP_INCLUDES) -m32 -mno-sse -mno-mmx -Os -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-pie -c $< -o $@

$(KERNEL32_SKRN): $(LDS32) tools/linker/skrn-header.ld tools/mkskrn.py $(BUILD_OBJ)/mb2_32.o $(BUILD_OBJ)/entry_i386.o $(BUILD_OBJ)/isr_i386.o $(BUILD_OBJ)/usermode_i386.o $(BUILD_OBJ)/kernel_i386.o $(I386_MODULE_OBJS) | $(I386_OUT_DIR)
	@set -e; tmp=$$(mktemp -d); trap 'rm -rf "$$tmp"' EXIT; \
	$(I386_LD) -m elf_i386 -T $(LDS32) -o "$$tmp/link" \
		$(BUILD_OBJ)/mb2_32.o $(BUILD_OBJ)/entry_i386.o $(BUILD_OBJ)/isr_i386.o $(BUILD_OBJ)/usermode_i386.o $(BUILD_OBJ)/kernel_i386.o $(I386_MODULE_OBJS); \
	$(I386_OBJCOPY) -O binary "$$tmp/link" "$$tmp/kernel"; \
	python3 tools/mkskrn.py check --profile i386 "$$tmp/kernel"; \
	mv "$$tmp/kernel" $@

$(KERNEL64_SKRN): $(LDS64) tools/linker/skrn-header.ld tools/mkskrn.py $(BUILD_OBJ)/mb2_64.o $(BUILD_OBJ)/entry_x64.o $(BUILD_OBJ)/isr_x64.o $(BUILD_OBJ)/usermode_x64.o $(BUILD_OBJ)/kernel_x64.o $(X64_MODULE_OBJS) | $(X64_OUT_DIR)
	@set -e; tmp=$$(mktemp -d); trap 'rm -rf "$$tmp"' EXIT; \
	$(X64_LD) -m elf_x86_64 -T $(LDS64) -o "$$tmp/link" \
		$(BUILD_OBJ)/mb2_64.o $(BUILD_OBJ)/entry_x64.o $(BUILD_OBJ)/isr_x64.o $(BUILD_OBJ)/usermode_x64.o $(BUILD_OBJ)/kernel_x64.o $(X64_MODULE_OBJS); \
	$(X64_OBJCOPY) -O binary "$$tmp/link" "$$tmp/kernel"; \
	python3 tools/mkskrn.py check --profile x86_64 "$$tmp/kernel"; \
	mv "$$tmp/kernel" $@

$(KERNELFLP_SKRN): $(LDSFLP) tools/linker/skrn-header.ld tools/mkskrn.py $(BUILD_OBJ)/entry_floppy_i386.o $(BUILD_OBJ)/isr_floppy_i386.o $(BUILD_OBJ)/usermode_floppy_i386.o $(BUILD_OBJ)/kernel_i386_floppy.o $(BUILD_OBJ)/floppy_early_smod.o $(FLP_MODULE_OBJS) | $(FLP_OUT_DIR)
	@set -e; tmp=$$(mktemp -d); trap 'rm -rf "$$tmp"' EXIT; \
	$(I386_LD) -m elf_i386 --gc-sections -T $(LDSFLP) -o "$$tmp/link" \
		$(BUILD_OBJ)/entry_floppy_i386.o $(BUILD_OBJ)/isr_floppy_i386.o $(BUILD_OBJ)/usermode_floppy_i386.o $(BUILD_OBJ)/kernel_i386_floppy.o $(BUILD_OBJ)/floppy_early_smod.o $(FLP_MODULE_OBJS); \
	$(I386_OBJCOPY) -O binary "$$tmp/link" "$$tmp/kernel"; \
	python3 tools/mkskrn.py check --profile i386-floppy "$$tmp/kernel"; \
	mv "$$tmp/kernel" $@

user-programs:
	$(if $(strip $(USERLAND_TARGETS)),$(MAKE) -C src/userland ARCH=i386 $(USERLAND_TARGETS),@true)
	$(if $(strip $(USERLAND_TARGETS)),$(MAKE) -C src/userland ARCH=x86_64 $(USERLAND_TARGETS),@true)

.PHONY: sinit process-check
sinit:
	$(MAKE) -C src/userland ARCH=i386 sinit
	$(MAKE) -C src/userland ARCH=x86_64 sinit

process-check:
	$(MAKE) -C src/userland ARCH=i386 process-check
	$(MAKE) -C src/userland ARCH=x86_64 process-check

$(ISO32): user-programs $(SMOD_I386_FILES) $(KERNEL32_SKRN) tools/mkiso-i386.sh tools/mkiso-slb.sh tools/stage-userland.sh $(SLB_SOURCES) | $(IMAGE_OUT_DIR)
	chmod +x tools/mkiso-i386.sh
	$(USERLAND_STAGE_ENV) SMOD_MODULES='$(SMOD_DRIVERS)' ./tools/mkiso-i386.sh

$(ISO64): user-programs $(SMOD_X64_FILES) $(KERNEL64_SKRN) tools/mkiso-x86_64.sh tools/mkiso-slb.sh tools/stage-userland.sh $(SLB_SOURCES) | $(IMAGE_OUT_DIR)
	chmod +x tools/mkiso-x86_64.sh
	$(USERLAND_STAGE_ENV) SMOD_MODULES='$(SMOD_DRIVERS)' ./tools/mkiso-x86_64.sh

$(IMG32): user-programs $(SMOD_I386_FILES) $(KERNELFLP_SKRN) tools/mkimg-32.sh tools/mkswap.py tools/stage-userland.sh src/boot/slb/platform/x86/bios/floppy/stage1.asm src/boot/slb/platform/x86/bios/floppy/stage2.asm $(SLB_SOURCES) rootfs/i386-floppy/boot/slb/slb.cfg | $(IMAGE_OUT_DIR)
	chmod +x tools/mkimg-32.sh
	$(USERLAND_STAGE_ENV) FLOPPY_SWAP_KIB='$(FLOPPY_SWAP_KIB)' SMOD_MODULES='$(SMOD_DRIVERS)' ./tools/mkimg-32.sh

iso-32: $(ISO32)

iso-64: $(ISO64)

iso-x86_64: $(ISO64)

floppy-kernel32: $(KERNELFLP_SKRN)

img-32: $(IMG32)

.PHONY: media run
media:
	python3 tools/mkmedia.py "$(MEDIA_DIR)" "$(MEDIA_OUT)" --disk-mib $(MEDIA_DISK_MIB)

run: run-32

run-32: $(ISO32) media
	$(QEMU32) $(QEMU_AUDIO_ARGS) -boot d -cdrom $(ISO32) $(MEDIA_IDE_ARGS) $(MEDIA_FLOPPY_ARG)0

run-64 run-x86_64: $(ISO64) media
	$(QEMU64) $(QEMU_AUDIO_ARGS) -boot d -cdrom $(ISO64) $(MEDIA_IDE_ARGS) $(MEDIA_FLOPPY_ARG)0

run-img-32: $(IMG32) media
	$(QEMUFLP) $(QEMU_AUDIO_ARGS) -boot a -drive file=$(IMG32),format=raw,if=floppy,index=0 $(MEDIA_IDE_ARGS) $(MEDIA_FLOPPY_ARG)1


clean:
	rm -rf $(BUILD_DIR)
	$(MAKE) -C src/userland clean

.PHONY: scheduler-check
scheduler-check:
	@mkdir -p build
	$(CC) -Wall -Wextra -Werror -Iinclude -Isrc/kernel/core/process tools/tests/scheduler_policy_test.c -o build/scheduler_policy_test
	./build/scheduler_policy_test

.PHONY: password-check
password-check:
	@mkdir -p build
	$(CC) -O2 -Wall -Wextra -Werror -Iinclude -Isrc/kernel/core/process tools/tests/password_test.c src/kernel/core/process/password_core.c -o build/password_test
	./build/password_test

.PHONY: skrn-check native-check
skrn-check: $(KERNEL32_SKRN) $(KERNEL64_SKRN) $(KERNELFLP_SKRN)
	python3 -m unittest discover -s tools/tests -p 'test_skrn.py'
	python3 tools/mkskrn.py check --profile i386 $(KERNEL32_SKRN)
	python3 tools/mkskrn.py check --profile x86_64 $(KERNEL64_SKRN)
	python3 tools/mkskrn.py check --profile i386-floppy $(KERNELFLP_SKRN)
	grub-file --is-x86-multiboot2 $(KERNEL32_SKRN)
	grub-file --is-x86-multiboot2 $(KERNEL64_SKRN)

native-check: skrn-check smod-check user-programs
	$(MAKE) -C src/userland ARCH=i386 check
	$(MAKE) -C src/userland ARCH=x86_64 check

$(COMPILE_OBJS): Makefile
-include $(COMPILE_OBJS:.o=.d)

.PHONY: swap-check
swap-check:
	mkdir -p build/host-tests
	cc -std=c99 -O2 -Wall -Wextra -Iinclude -Isrc/kernel/core/fs -Isrc/kernel/core/mm -Isrc/kernel/core/posix -Isrc/kernel/core/usermode -Isrc/kernel/core/paging -Isrc/kernel/core/sprg tools/tests/swap_core_test.c src/kernel/core/mm/swap_core.c src/kernel/core/fs/block_core.c -o build/host-tests/swap-core
	build/host-tests/swap-core
	cc -std=c99 -O2 -Wall -Wextra -Iinclude -Isrc/kernel/core/fs -Isrc/kernel/core/posix tools/tests/swap_storage_test.c src/kernel/core/fs/swap_storage_core.c src/kernel/core/fs/block_core.c -o build/host-tests/swap-storage
	build/host-tests/swap-storage
	cc -std=c99 -O2 -Wall -Wextra -Iinclude -Isrc/kernel/core/fs -Isrc/kernel/core/mm -Isrc/kernel/core/posix -Isrc/kernel/core/usermode -Isrc/kernel/core/paging -Isrc/kernel/core/sprg tools/tests/user_vm_swap_test.c src/kernel/core/usermode/user_vm_core.c src/kernel/core/mm/swap_core.c src/kernel/core/fs/block_core.c -o build/host-tests/vm-swap
	build/host-tests/vm-swap
	python3 -m unittest discover -s tools/tests -p 'test_mkswap.py'

.PHONY: partition-check
partition-check:
	mkdir -p build/host-tests
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -Iinclude -Isrc/kernel/core/fs tools/tests/mbr_test.c src/kernel/core/fs/block_core.c -o build/host-tests/mbr
	build/host-tests/mbr

.PHONY: custom custom-32 custom-64

custom: custom-32 custom-64

custom-32:
	$(MAKE) -C src/custom ARCH=i386

custom-64:
	$(MAKE) -C src/custom ARCH=x86_64

.PHONY: demos
demos:
	$(MAKE) -C src/demos ARCH=i386
	$(MAKE) -C src/demos ARCH=x86_64
	mkdir -p build/artifacts/demos
	@set -eu; img=build/artifacts/demos/demos.img.tmp; \
	trap 'rm -f "$$img"' EXIT; \
	truncate -s 1474560 "$$img"; \
	mkfs.fat -F 12 -n SYSTEM1DEMO "$$img"; \
	for arch in i386 x86_64; do \
	    mmd -i "$$img" "::/$$arch"; \
	    for prg in build/artifacts/demos/$$arch/*.prg; do \
	        [ -f "$$prg" ] || continue; \
	        mcopy -i "$$img" "$$prg" "::/$$arch/"; \
	    done; \
	done; \
	mv "$$img" build/artifacts/demos/demos.img

.PHONY: floppy-check
floppy-check:
	$(MAKE) img-32 WITH_TESTS=1
	mkdir -p build/host-tests
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -Iinclude -Isrc/kernel/core/fs -Isrc/kernel/arch/i386/modules/klog tools/tests/floppy_idle_test.c src/kernel/core/fs/floppy_controller_core.c src/kernel/core/fs/block_core.c -o build/host-tests/floppy-idle
	build/host-tests/floppy-idle
	python3 tools/tests/qemu_floppy_cache.py
