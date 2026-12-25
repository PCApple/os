CC = gcc
CFLAGS = -std=c99 -g -O0 -Wall -Wextra -fno-builtin -ffunction-sections -fdata-sections
BUILD = .build

# Each suite has its own main and can link its own fixtures and kernel objects.
HOST_SUITES := fs_lookup commands
SUITE_BINS := $(addprefix $(BUILD)/,$(HOST_SUITES))

QEMU ?= qemu-system-i386
SCHEDULER_BUILD := $(BUILD)/scheduler
SCHEDULER_CFLAGS := -m32 -std=c99 -g -O0 -Wall -Wextra -ffreestanding \
	-fno-builtin -fno-pie -fno-stack-protector -ffunction-sections -fdata-sections
SCHEDULER_KERNEL := $(addprefix $(SCHEDULER_BUILD)/kernel/,scheduler.o thread.o \
	heap.o pic.o strings.o utils.o tests.o asm/boot.o asm/int_table.o asm/cxt_switch.o)
SCHEDULER_OBJECTS := $(SCHEDULER_KERNEL) $(SCHEDULER_BUILD)/kernel/tests/scheduler_fixture.o \
	$(SCHEDULER_BUILD)/kernel/tests/scheduler_cases.o

LIVE_KERNEL := $(SCHEDULER_KERNEL) $(addprefix $(SCHEDULER_BUILD)/kernel/, \
	pit.o int.o gdt.o asm/lgdt.o mem.o tests/keyboard_stub.o)
RMS_OBJECTS := $(LIVE_KERNEL) $(SCHEDULER_BUILD)/kernel/print.o $(SCHEDULER_BUILD)/kernel/terminal.o $(SCHEDULER_BUILD)/kernel/tests/rms.o
PIT_OBJECTS := $(LIVE_KERNEL) $(SCHEDULER_BUILD)/kernel/tests/pit_scheduler.o

.PHONY: test all scheduler pit threads rms coverage sanitize clean
test: all
	@result=0; for suite in $(SUITE_BINS); do "$$suite" || result=1; done; exit $$result

all: $(SUITE_BINS)

$(BUILD):
	mkdir -p $@

$(BUILD)/kernel: | $(BUILD)
	mkdir -p $@

$(BUILD)/%.o: %.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/kernel/%.o: ../src/%.c | $(BUILD)/kernel
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(SUITE_BINS): $(BUILD)/%: $(BUILD)/%.o $(BUILD)/runner.o
	$(CC) $(CFLAGS) $(LDFLAGS) $^ -Wl,--gc-sections $(LDLIBS) -o $@

$(BUILD)/fs_lookup: $(BUILD)/kernel/fs.o $(BUILD)/kernel/strings.o

# Run the same scheduler cases headlessly without disk images.
scheduler: $(SCHEDULER_BUILD)/scheduler.elf
pit: $(SCHEDULER_BUILD)/pit.elf
threads rms: $(SCHEDULER_BUILD)/rms.elf
scheduler pit threads rms keyboard:
	@status=0; timeout 15s $(QEMU) -kernel "$<" -display none -serial none -monitor none \
		-no-reboot -debugcon stdio -device isa-debug-exit,iobase=0xf4,iosize=4 || status=$$?; \
	case $$status in \
		33) exit 0 ;; \
		35) exit 1 ;; \
		*) echo "Test guest stopped before completion (QEMU status $$status)" >&2; exit 1 ;; \
	esac

$(SCHEDULER_BUILD)/rms.elf: $(RMS_OBJECTS) ../src/casos.ld Makefile
	$(LD) -m elf_i386 --gc-sections -T ../src/casos.ld --wrap=scheduler_handle_tick -o $@ $(RMS_OBJECTS)

# Link the real IRQ handler and allocator without the deterministic suite's wrappers.
$(SCHEDULER_BUILD)/pit.elf: $(PIT_OBJECTS) ../src/casos.ld Makefile
	$(LD) -m elf_i386 --gc-sections -T ../src/casos.ld -o $@ $(PIT_OBJECTS)

$(SCHEDULER_BUILD)/scheduler.elf: $(SCHEDULER_OBJECTS) ../src/casos.ld Makefile
	$(LD) -m elf_i386 --gc-sections -T ../src/casos.ld --wrap=mem_kalloc --wrap=mem_kfree \
		--wrap=irq_handler -o $@ $(SCHEDULER_OBJECTS)

$(SCHEDULER_BUILD)/kernel/scheduler.o: SCHEDULER_CFLAGS += -fstack-protector-strong -mstack-protector-guard=global
$(SCHEDULER_BUILD)/kernel/tests/scheduler_fixture.o: CPPFLAGS += -DSCHEDULER_STANDALONE

$(SCHEDULER_BUILD)/kernel/%.o: ../src/%.c Makefile
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(SCHEDULER_CFLAGS) -MMD -MP -c $< -o $@

$(SCHEDULER_BUILD)/kernel/%.o: ../src/%.S Makefile
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) -m32 -fno-pie -MMD -MP -c $< -o $@

# Keep coverage separate and report it even when a test case fails.
coverage:
	$(MAKE) BUILD=.coverage CFLAGS='$(CFLAGS) --coverage' all
	find .coverage -name '*.gcda' -delete
	@result=0; $(MAKE) BUILD=.coverage CFLAGS='$(CFLAGS) --coverage' test || result=$$?; \
		gcov -f -b -c -o .coverage/kernel ../src/fs.c || exit $$?; exit $$result

sanitize:
	ASAN_OPTIONS=detect_leaks=0 $(MAKE) BUILD=.sanitize CFLAGS='$(CFLAGS) -fsanitize=address,undefined -fno-omit-frame-pointer' test

clean:
	rm -rf .build .coverage .sanitize fs.c.gcov

-include $(wildcard $(BUILD)/*.d $(BUILD)/kernel/*.d)
-include $(sort $(SCHEDULER_OBJECTS:.o=.d) $(PIT_OBJECTS:.o=.d) $(RMS_OBJECTS:.o=.d))

.PHONY: thread-fs
thread-fs:
	$(MAKE) -C ../src tests/thread_fs.elf
	./run-thread-fs.sh --headless

STRESS_OBJECTS := $(LIVE_KERNEL) $(addprefix $(SCHEDULER_BUILD)/kernel/tests/,scheduler_stress.o register_probe.o)
-include $(STRESS_OBJECTS:.o=.d)

$(SCHEDULER_BUILD)/stress.elf: $(STRESS_OBJECTS) ../src/casos.ld Makefile
	$(LD) -m elf_i386 --gc-sections -T ../src/casos.ld --wrap=scheduler_handle_tick -o $@ $(STRESS_OBJECTS)

.PHONY: stress
stress: $(SCHEDULER_BUILD)/stress.elf
	QEMU="$(QEMU)" ./scheduler-stress.sh "$<" $(CASES)

# Inject Set 1 bytes through the emulated i8042 and run the real IRQ1 path.
KEYBOARD_OBJECTS := $(addprefix $(SCHEDULER_BUILD)/kernel/,asm/boot.o asm/int_table.o \
	asm/lgdt.o gdt.o int.o pic.o mem.o strings.o utils.o keyboard_driver.o \
	circular_queue.o tests/keyboard.o)
-include $(KEYBOARD_OBJECTS:.o=.d)
.PHONY: keyboard
keyboard: $(SCHEDULER_BUILD)/keyboard.elf

$(SCHEDULER_BUILD)/keyboard.elf: $(KEYBOARD_OBJECTS) ../src/casos.ld Makefile
	$(LD) -m elf_i386 --gc-sections -T ../src/casos.ld --wrap=keyboard_handler -o $@ $(KEYBOARD_OBJECTS)

# Run the shell commands against the kernel filesystem and a RAM disk.
.PHONY: commands
commands: $(BUILD)/commands
	$<

COMMAND_OBJECTS := $(addprefix $(BUILD)/kernel/programs/,cd.o ls.o mkdir.o)
$(COMMAND_OBJECTS): | $(BUILD)/kernel/programs
$(BUILD)/kernel/programs: | $(BUILD)/kernel
	mkdir -p $@
# Keep the shell command separate from the host libc mkdir symbol.
$(BUILD)/commands.o $(BUILD)/kernel/programs/mkdir.o: CPPFLAGS += -Dmkdir=command_mkdir
$(BUILD)/commands: $(COMMAND_OBJECTS) $(addprefix $(BUILD)/kernel/,fs.o strings.o block_cache.o print.o)
-include $(COMMAND_OBJECTS:.o=.d)
