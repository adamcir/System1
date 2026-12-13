I386_CC ?= $(shell command -v i686-elf-gcc 2>/dev/null || command -v i686-linux-gnu-gcc 2>/dev/null || command -v gcc 2>/dev/null)
I386_LD ?= $(shell command -v i686-elf-ld 2>/dev/null || command -v i686-linux-gnu-ld 2>/dev/null || command -v ld 2>/dev/null)

ROOT_DIR := ../..
ARCH ?= i386
BUILD_DIR := build/$(ARCH)
ifeq ($(ARCH),x86_64)
I386_CC := $(shell command -v x86_64-elf-gcc 2>/dev/null || command -v x86_64-linux-gnu-gcc 2>/dev/null || command -v gcc)
I386_LD := $(shell command -v x86_64-elf-ld 2>/dev/null || command -v x86_64-linux-gnu-ld 2>/dev/null || command -v ld)
ARCH_FLAGS := -m64 -mno-red-zone -mgeneral-regs-only -fno-asynchronous-unwind-tables -fno-unwind-tables
LD_ARCH := elf_x86_64
else
ARCH_FLAGS := -m32 -mno-sse -mno-mmx
LD_ARCH := elf_i386
endif
SMU_DIR := smu
CFLAGS := -ffreestanding -fno-pic -fno-pie -fno-stack-protector -nostdlib -nostdinc -Os -Wall -Wextra -I$(ROOT_DIR)/include

SMU_FS_COMMANDS := cat ls mkdir pwd rm touch ln readlink write stat
SMU_CORE_COMMANDS := echo help history clear sleep true false
SMU_SYSTEM_COMMANDS := kconfig reboot shutdown sync ps top kill killall renice spawn syslogon whoami id users useradd passwd hostname usermod admdo groupadd groups gpasswd chmod chown chgrp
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

.PHONY: all check clean smu sinit process-check bomb

all: smu sinit
smu: $(MSH_PRG) $(COMMAND_PRGS)
sinit: $(BUILD_DIR)/init.prg
process-check: $(BUILD_DIR)/proctest.prg
bomb: $(BUILD_DIR)/bomb.prg

$(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/crt0.o: crt0.$(ARCH).S | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(BUILD_DIR)/unistd.o: $(ROOT_DIR)/src/lib/user/unistd.c $(ROOT_DIR)/include/system1/task.h $(ROOT_DIR)/include/system1/user.h $(ROOT_DIR)/include/system1/permissions.h $(ROOT_DIR)/include/system1/unistd.h $(ROOT_DIR)/include/system1/wait.h | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(BUILD_DIR)/syscall.o: $(ROOT_DIR)/src/lib/user/syscall.c | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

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

$(BUILD_DIR)/init.o: sinit/init.c | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(BUILD_DIR)/redir.o: $(SMU_DIR)/shell/redir.c $(SMU_DIR)/shell/redir.h | $(BUILD_DIR)
	$(I386_CC) $(CFLAGS) $(ARCH_FLAGS) -c $< -o $@

$(MSH_PRG): linker.shell.$(ARCH).ld $(BUILD_DIR)/msh.o $(BUILD_DIR)/redir.o $(COMMON_OBJS)
	$(I386_LD) -m $(LD_ARCH) -T linker.shell.$(ARCH).ld --oformat=binary -o $@ $(BUILD_DIR)/msh.o $(BUILD_DIR)/redir.o $(COMMON_OBJS)

$(BUILD_DIR)/%.prg: linker.command.$(ARCH).ld $(BUILD_DIR)/%.o $(COMMON_OBJS)
	$(I386_LD) -m $(LD_ARCH) -T linker.command.$(ARCH).ld --oformat=binary -o $@ $(BUILD_DIR)/$*.o $(COMMON_OBJS)

check: all
	@for f in $(MSH_PRG) $(COMMAND_PRGS) $(BUILD_DIR)/init.prg; do \
		test "$$(od -An -tx1 -N4 $$f | tr -d ' \n')" = "53505247" || exit 1; \
		size="$$(stat -c '%s' $$f)"; \
		test "$$size" -le 65536 || { echo "$$f exceeds SPRG 64 KiB file limit ($$size bytes)"; exit 1; }; \
	done

clean:
	rm -rf build
