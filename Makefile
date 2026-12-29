NAME = apod

PKGS = 'concord = 2.4.0' libcurl libcjson sqlite3
STANDARD = -ansi
CPPFLAGS += -D_POSIX_C_SOURCE=200809L $(shell pkg-config --cflags $(PKGS))
CFLAGS = $(STANDARD) -pedantic-errors -Wall -Wextra -Werror -Wshadow -Wconversion -Wstrict-prototypes -Wmissing-prototypes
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
TESTS = $(patsubst tests/%.c, $(BUILD)/.tests/%, $(wildcard tests/test_*.c))
FILES = $(wildcard src/*.[ch] tests/*.[ch])

# Removing a source changes the directory timestamp, not the remaining objects.
$(BUILD)/$(NAME): $(OBJS) src
	$(CC) $(LDFLAGS) $(OBJS) -o $@ $(LDLIBS)

check-deps:
	@pkg-config --print-errors --exists $(PKGS)

# -MMD writes a .d file next to each .o listing the headers it included
$(BUILD)/%.o: src/%.c Makefile | check-deps
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(OBJS:.o=.d) $(TESTS:=.d)

# a test links every object except main.o, so it can call anything in src
TEST_OBJS = $(filter-out $(BUILD)/main.o, $(OBJS))
$(BUILD)/.tests/%: tests/%.c $(TEST_OBJS) src
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -UNDEBUG -I src -MMD -MP -MF $@.d -MT $@ $(LDFLAGS) $< $(TEST_OBJS) -o $@ $(LDLIBS)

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

lint: check-deps
	clang-tidy --quiet $(FILES) -- $(STANDARD) $(CPPFLAGS) -I src

# everything ci would run
check: $(BUILD)/$(NAME) check-fmt lint test

clean:
	rm -rf build

.PHONY: check-deps release run test fmt check-fmt lint check clean

# Build the release as your normal user before installing it system-wide.
unit = $(NAME).service
unitfile = $(DESTDIR)/etc/systemd/system/$(unit)
program = /usr/local/libexec/$(NAME)
marker = \# Managed by $(NAME) install-systemd

# Avoid replacing or stopping an unrelated service with the same name.
check-systemd-paths:
	@if test -e "$(unitfile)" || test -e "$(DESTDIR)$(program)"; then \
	    test -f "$(unitfile)" && grep -Fxq '$(marker)' "$(unitfile)" || \
	        { echo "conflicting installation for $(unit)" >&2; exit 1; }; \
	fi
ifeq ($(DESTDIR),)
	@if test ! -f "$(unitfile)" && systemctl cat "$(unit)" >/dev/null 2>&1; then \
	    echo "$(unit) already exists elsewhere" >&2; exit 1; \
	fi
endif

install-systemd: systemd/$(unit) check-systemd-paths
	@test -x build/release/$(NAME) || { echo "run make release first" >&2; exit 1; }
	@grep -Fxq '$(marker)' systemd/$(unit) || { echo "missing unit marker" >&2; exit 1; }
ifeq ($(DESTDIR),)
	@bash systemd/credentials.sh
endif
	install -DT -m 755 build/release/$(NAME) "$(DESTDIR)$(program)"
	install -DT -m 644 systemd/$(unit) "$(unitfile)"
ifeq ($(DESTDIR),)
	systemctl daemon-reload
	systemctl reenable $(unit)
	if systemctl is-failed --quiet $(unit); then systemctl reset-failed $(unit); fi
	systemctl restart $(unit)
endif

uninstall-systemd: check-systemd-paths
ifeq ($(DESTDIR),)
	if test -f "$(unitfile)"; then systemctl disable --now $(unit); fi
endif
	rm -f "$(unitfile)" "$(DESTDIR)$(program)"
ifeq ($(DESTDIR),)
	systemctl daemon-reload
endif

.PHONY: check-systemd-paths install-systemd uninstall-systemd
