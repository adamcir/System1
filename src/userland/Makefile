I386_CC ?= $(shell command -v i686-elf-gcc 2>/dev/null || command -v i686-linux-gnu-gcc 2>/dev/null || command -v gcc 2>/dev/null)
I386_LD ?= $(shell command -v i686-elf-ld 2>/dev/null || command -v i686-linux-gnu-ld 2>/dev/null || command -v ld 2>/dev/null)

AR ?= ar
ROOT_DIR := ../..
ARCH ?= i386
BUILD_DIR := build/$(ARCH)
SPRG_VERSION ?= 2
ifeq ($(ARCH),x86_64)
I386_CC := $(shell command -v x86_64-elf-gcc 2>/dev/null || command -v x86_64-linux-gnu-gcc 2>/dev/null || command -v gcc)
I386_LD := $(shell command -v x86_64-elf-ld 2>/dev/null || command -v x86_64-linux-gnu-ld 2>/dev/null || command -v ld)
ARCH_FLAGS := -m64 -mno-red-zone -mgeneral-regs-only -fno-asynchronous-unwind-tables -fno-unwind-tables
LD_ARCH := elf_x86_64
SPRG_ARCH := 2
else
ARCH_FLAGS := -m32 -mno-sse -mno-mmx
LD_ARCH := elf_i386
SPRG_ARCH := 1
endif

ifeq ($(SPRG_VERSION),1)
COMMAND_LINKER := linker.command.$(ARCH).ld
SHELL_LINKER := linker.shell.$(ARCH).ld
else ifeq ($(SPRG_VERSION),2)
COMMAND_LINKER := linker.sprg.v2.ld
SHELL_LINKER := $(COMMAND_LINKER)
SPRG_LINK_FLAGS := --defsym=__sprg_arch=$(SPRG_ARCH)
else
$(error Unsupported SPRG_VERSION $(SPRG_VERSION))
endif
SPRG_FORMAT_STAMP := $(BUILD_DIR)/.sprg-v$(SPRG_VERSION)
SMU_DIR := smu
CFLAGS := -ffreestanding -fno-pic -fno-pie -fno-stack-protector -nostdlib -nostdinc -Os -Wall -Wextra -I$(ROOT_DIR)/include -MMD -MP

SMU_FS_COMMANDS := cat ls mkdir pwd rm touch ln readlink write stat
SMU_CORE_COMMANDS := echo help history clear sleep true false
SMU_SYSTEM_COMMANDS := kconfig reboot shutdown sync ps top kill killall renice spawn syslogon whoami id users useradd passwd hostname usermod admdo groupadd groups gpasswd chmod chown chgrp swapon swapoff swapmove swapstat mount umount
SMU_EDITOR_COMMANDS := adatext
SMU_DIAG_COMMANDS := bomb
SMU_COMMANDS := $(SMU_FS_COMMANDS) $(SMU_CORE_COMMANDS) $(SMU_SYSTEM_COMMANDS) $(SMU_EDITOR_COMMANDS) $(SMU_DIAG_COMMANDS)

SMU_FS_OBJS := $(addprefix $(BUILD_DIR)/,$(addsuffix .o,$(SMU_FS_COMMANDS)))
SMU_CORE_OBJS := $(addprefix $(BUILD_DIR)/,$(addsuffix .o,$(SMU_CORE_COMMANDS)))
SMU_SYSTEM_OBJS := $(addprefix $(BUILD_DIR)/,$(addsuffix .o,$(SMU_SYSTEM_COMMANDS)))
SMU_EDITOR_OBJS := $(addprefix $(BUILD_DIR)/,$(addsuffix .o,$(SMU_EDITOR_COMMANDS)))
COMMAND_PRGS := $(addprefix $(BUILD_DIR)/,$(addsuffix .prg,$(SMU_COMMANDS)))
MSH_PRG := $(BUILD_DIR)/msh.prg

COMMON_OBJS := \
	$(BUILD_DIR)/crt0.o \
	$(BUILD_DIR)/unistd.o \
	$(BUILD_DIR)/syscall.o \
	$(BUILD_DIR)/errno.o
SCURSES_LIB := $(BUILD_DIR)/libscurses.a
USERLAND_OBJS := $(COMMON_OBJS) $(BUILD_DIR)/scurses.o $(COMMAND_PRGS:.prg=.o) \
	$(addprefix $(BUILD_DIR)/,msh.o redir.o init.o proctest.o vmtest.o mounttest.o)

.PHONY: all check clean smu sinit process-check bomb

all: smu sinit
smu: $(MSH_PRG) $(COMMAND_PRGS)
sinit: $(BUILD_DIR)/init.prg
process-check: $(BUILD_DIR)/proctest.prg $(BUILD_DIR)/mounttest.prg $(if $(filter 2,$(SPRG_VERSION)),$(BUILD_DIR)/vmtest.prg)
bomb: $(BUILD_DIR)/bomb.prg

$(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/crt0.o: crt0.$(ARCH).S | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(BUILD_DIR)/unistd.o: $(ROOT_DIR)/src/lib/user/unistd.c $(ROOT_DIR)/include/system1/task.h $(ROOT_DIR)/include/system1/user.h $(ROOT_DIR)/include/system1/permissions.h $(ROOT_DIR)/include/system1/unistd.h $(ROOT_DIR)/include/system1/wait.h | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(BUILD_DIR)/syscall.o: $(ROOT_DIR)/src/lib/user/syscall.c | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(BUILD_DIR)/scurses.o: $(ROOT_DIR)/src/lib/user/scurses.c | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(SCURSES_LIB): $(BUILD_DIR)/scurses.o
	$(AR) rcs $@ $<

$(BUILD_DIR)/errno.o: $(ROOT_DIR)/src/lib/user/errno.c | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(BUILD_DIR)/msh.o: $(SMU_DIR)/shell/msh.c $(SMU_DIR)/shell/redir.h | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(SMU_FS_OBJS): $(BUILD_DIR)/%.o: $(SMU_DIR)/fs/%.c $(SMU_DIR)/system/permutil.h $(ROOT_DIR)/include/system1/permissions.h | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(SMU_CORE_OBJS): $(BUILD_DIR)/%.o: $(SMU_DIR)/core/%.c | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(SMU_SYSTEM_OBJS): $(BUILD_DIR)/%.o: $(SMU_DIR)/system/%.c $(SMU_DIR)/system/taskutil.h $(SMU_DIR)/system/authutil.h $(SMU_DIR)/system/permutil.h $(ROOT_DIR)/include/system1/task.h $(ROOT_DIR)/include/system1/user.h $(ROOT_DIR)/include/system1/permissions.h | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(SMU_EDITOR_OBJS): $(BUILD_DIR)/%.o: $(SMU_DIR)/editor/%.c | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(BUILD_DIR)/bomb.o: $(SMU_DIR)/diagnostics/bomb.c $(ROOT_DIR)/include/system1/wait.h $(ROOT_DIR)/include/system1/unistd.h $(ROOT_DIR)/include/system1/task.h | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(BUILD_DIR)/proctest.o: tests/proctest.c | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(BUILD_DIR)/mounttest.o: tests/mounttest.c | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(BUILD_DIR)/vmtest.o: tests/vmtest.c | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(BUILD_DIR)/init.o: sinit/init.c | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(BUILD_DIR)/redir.o: $(SMU_DIR)/shell/redir.c $(SMU_DIR)/shell/redir.h | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(SPRG_FORMAT_STAMP): | $(BUILD_DIR)
	rm -f $(BUILD_DIR)/.sprg-v1 $(BUILD_DIR)/.sprg-v2
	touch $@

$(MSH_PRG): $(SHELL_LINKER) $(SPRG_FORMAT_STAMP) $(BUILD_DIR)/msh.o $(BUILD_DIR)/redir.o $(COMMON_OBJS)
	$(I386_LD) -m $(LD_ARCH) $(SPRG_LINK_FLAGS) -T $(SHELL_LINKER) --oformat=binary -o $@ $(BUILD_DIR)/msh.o $(BUILD_DIR)/redir.o $(COMMON_OBJS)

$(BUILD_DIR)/adatext.prg: $(COMMAND_LINKER) $(SPRG_FORMAT_STAMP) $(BUILD_DIR)/adatext.o $(COMMON_OBJS) $(SCURSES_LIB)
	$(I386_LD) -m $(LD_ARCH) $(SPRG_LINK_FLAGS) -T $(COMMAND_LINKER) --oformat=binary -o $@ $(BUILD_DIR)/adatext.o $(COMMON_OBJS) $(SCURSES_LIB)

$(BUILD_DIR)/%.prg: $(COMMAND_LINKER) $(SPRG_FORMAT_STAMP) $(BUILD_DIR)/%.o $(COMMON_OBJS)
	$(I386_LD) -m $(LD_ARCH) $(SPRG_LINK_FLAGS) -T $(COMMAND_LINKER) --oformat=binary -o $@ $(BUILD_DIR)/$*.o $(COMMON_OBJS)

check: all
	@for f in $(MSH_PRG) $(COMMAND_PRGS) $(BUILD_DIR)/init.prg; do \
		test "$$(od -An -tx1 -N8 $$f | tr -d ' \n')" = "535052470$(SPRG_VERSION)000000" || exit 1; \
	done

clean:
	rm -rf build

$(USERLAND_OBJS): Makefile
-include $(USERLAND_OBJS:.o=.d)
