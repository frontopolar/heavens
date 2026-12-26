NAME = apod

CC     = gcc
CFLAGS = -ansi -pedantic-errors -Wall -Wextra -Werror -Wshadow -Wconversion -Wstrict-prototypes -Wmissing-prototypes
PKGS = concord libcurl libcjson sqlite3
CFLAGS += -D_POSIX_C_SOURCE=200809L $(shell pkg-config --cflags $(PKGS))
LDLIBS = $(shell pkg-config --libs $(PKGS))

# make is a debug build with the sanitizers on, make release is the fast one
MODE = debug

ifeq ($(MODE), release)
    CFLAGS += -O2 -DNDEBUG
else
    CFLAGS  += -g -O0 -fsanitize=address,undefined -fno-omit-frame-pointer
    LDFLAGS += -fsanitize=address,undefined
endif

BUILD = build/$(MODE)
OBJS  = $(patsubst src/%.c, $(BUILD)/%.o, $(wildcard src/*.c))
TESTS = $(patsubst tests/%.c, $(BUILD)/tests/%, $(wildcard tests/test_*.c))
FILES = $(wildcard src/*.[ch] tests/*.[ch])

$(BUILD)/$(NAME): $(OBJS)
	$(CC) $(LDFLAGS) $(OBJS) -o $@ $(LDLIBS)

# -MMD writes a .d file next to each .o listing the headers it included
$(BUILD)/%.o: src/%.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(OBJS:.o=.d)
-include $(TESTS:=.d)

# a test links every object except main.o, so it can call anything in src
$(BUILD)/tests/%: tests/%.c $(filter-out $(BUILD)/main.o, $(OBJS))
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -MMD -MP -I src $(LDFLAGS) $< $(filter %.o,$^) -o $@ $(LDLIBS)

release:
	$(MAKE) MODE=release

run: $(BUILD)/$(NAME)
	./$(BUILD)/$(NAME) $(ARGS)

test: $(TESTS)
	@failed=0; for t in $(TESTS); do if ./$$t; then echo "pass  $$t"; else echo "FAIL  $$t"; failed=1; fi; done; exit $$failed

fmt:
	clang-format -i $(FILES)

check-fmt:
	clang-format --dry-run --Werror $(FILES)

lint:
	clang-tidy --quiet $(FILES) -- -ansi -D_POSIX_C_SOURCE=200809L $(shell pkg-config --cflags $(PKGS)) -I src

# everything ci would run
check: check-fmt lint test

clean:
	rm -rf build

.PHONY: release run test fmt check-fmt lint check clean
