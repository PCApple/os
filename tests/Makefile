CC = gcc
CFLAGS = -std=c99 -g -O0 -Wall -Wextra -fno-builtin -ffunction-sections -fdata-sections
BUILD = .build

# Each suite has its own main and can link its own fixtures and kernel objects.
HOST_SUITES := fs_lookup
SUITE_BINS := $(addprefix $(BUILD)/,$(HOST_SUITES))

.PHONY: test all coverage sanitize clean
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
