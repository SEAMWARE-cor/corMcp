#
# FILE            makefile
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
# corMcp - an MCP server for NGSI-LD brokers
#
#   make                 the corMcp binary (in this directory)
#   make test            build, and run the tests against a broker (BROKER_URL, default http://localhost:1026)
#   make unit-test       the unit tests: no broker needed (T=<text>: only those with the text in their name)
#   make test-san        ... under the address and undefined-behaviour sanitizers
#   make test-valgrind   ... under valgrind
#   make coverage        ... and the lines of each source file they ran
#   make install         $(PREFIX)/bin/corMcp (PREFIX=/usr/local; DESTDIR for packaging)
#   make uninstall
#   make clean
#
# Built on the cor-libs, as coraine is: SIBLING checkouts (../corRest, ../corJson, ...) built there,
# `-I..` and the archives linked by path. COR_LIBS=<dir> for checkouts elsewhere.
#
CC          = gcc
COR_LIBS   ?= ..
PREFIX     ?= /usr/local
DESTDIR    ?=
BUILD      ?= release

ifeq ($(BUILD),debug)
  OPT       = -g -O0
else
  OPT       = -O2
endif

CFLAGS      = $(OPT) -Wall -Werror -Wundef -Wno-format-truncation -fstack-protector-all -I$(COR_LIBS) -MMD -MP $(EXTRA_CFLAGS)

SOURCES     = src/corMcp.c src/rpc.c src/tools.c src/shape.c src/backendHttp.c src/str.c src/brokerTools.c src/docs.c src/sdm.c src/rules.c
OBJDIR      = obj/$(BUILD)
OBJECTS     = $(SOURCES:src/%.c=$(OBJDIR)/%.o)
DEPS        = $(OBJECTS:.o=.d) $(TEST_OBJECTS:.o=.d)

#
# Link order: a library before the ones it uses
#
COR_ARCHIVES = $(COR_LIBS)/corRest/libcorRest.a   \
               $(COR_LIBS)/corJson/libcorJson.a   \
               $(COR_LIBS)/corTree/libcorTree.a   \
               $(COR_LIBS)/corArgs/libcorArgs.a   \
               $(COR_LIBS)/corLog/libcorLog.a     \
               $(COR_LIBS)/corAlloc/libcorAlloc.a \
               $(COR_LIBS)/corBase/libcorBase.a

LIBS        = $(COR_ARCHIVES) -lssl -lcrypto -lz -lpthread -lm

#
# macOS: clang (no -Wformat-truncation: unknown there; corAlloc.h and CorAlloc.h are one file, either spelling
# finds it) and Homebrew's OpenSSL - OPENSSL=<prefix> for another
#
ifeq ($(shell uname -s),Darwin)
  OPENSSL    ?= $(shell brew --prefix openssl@3 2>/dev/null)
  CFLAGS     += -Wno-unknown-warning-option -Wno-nonportable-include-path -I$(OPENSSL)/include
  LDFLAGS    += -L$(OPENSSL)/lib
endif

#
# corMcpTest - the unit tests: test/<source>Test.c, one per source file, and the runner every cor library uses for its
# own (corBase/corUnitTest.c - in no archive). corMcpTest.c has corMcp.c in it: its main() is a function there.
#
TEST          = $(OBJDIR)/corMcpTest
TEST_SOURCES  = $(wildcard test/*Test.c)
TEST_OBJECTS  = $(TEST_SOURCES:%.c=$(OBJDIR)/%.o) $(OBJDIR)/test/corUnitTest.o
TEST_LIBS     = $(LIBS) $(TEST_LDFLAGS)

#
# The mocks - test/mocks.h names the functions that a test can replace: the linker sends the calls to them
#
ifeq ($(shell uname -s),Linux)
  TEST_SOURCES += test/mocks.c
  MOCKS         = $(shell awk -F', *' '/^COR_MOCK/ { print $$2 }' test/mocks.h)
  TEST_LIBS    += $(MOCKS:%=-Wl,--wrap=%)
endif

all: corMcp

corMcp: $(OBJECTS) $(COR_ARCHIVES)
	$(CC) -o $@ $(OBJECTS) $(LDFLAGS) $(LIBS)

#
# $(OBJDIR)/.flags - the objects are rebuilt when the compile line changes
#
$(OBJDIR)/.flags: FORCE
	@mkdir -p $(OBJDIR)
	@echo '$(CC) $(CFLAGS)' | cmp -s - $@ || echo '$(CC) $(CFLAGS)' > $@

$(OBJDIR)/%.o: src/%.c $(OBJDIR)/.flags
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJDIR)/test/%.o: test/%.c $(OBJDIR)/.flags
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJDIR)/test/corUnitTest.o: $(COR_LIBS)/corBase/corUnitTest.c $(OBJDIR)/.flags
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -D_GNU_SOURCE -c $< -o $@

$(TEST): $(TEST_OBJECTS) $(filter-out $(OBJDIR)/corMcp.o,$(OBJECTS)) $(COR_ARCHIVES)
	$(CC) -o $@ $(TEST_OBJECTS) $(filter-out $(OBJDIR)/corMcp.o,$(OBJECTS)) $(LDFLAGS) $(TEST_LIBS)

$(COR_ARCHIVES):
	@echo "missing $@ - corMcp builds against sibling checkouts of the cor-libs, built there (make in each), or COR_LIBS=<dir>"
	@false

test: corMcp
	test/run.sh

unit-test: $(TEST)
	$(TEST) $(T)

test-san:
	$(MAKE) BUILD=san EXTRA_CFLAGS="$(EXTRA_CFLAGS) -g -U_FORTIFY_SOURCE -fsanitize=address,undefined -fno-sanitize-recover=undefined" \
	        TEST_LDFLAGS="-fsanitize=address,undefined" obj/san/corMcpTest
	obj/san/corMcpTest $(T)

test-valgrind: $(TEST)
	valgrind -q --leak-check=full --errors-for-leak-kinds=definite,indirect --error-exitcode=9 $(TEST) $(T)

coverage:
	@rm -rf obj/cov/*.gcda obj/cov/test/*.gcda
	$(MAKE) BUILD=cov EXTRA_CFLAGS="$(EXTRA_CFLAGS) --coverage -O0" TEST_LDFLAGS=--coverage obj/cov/corMcpTest
	obj/cov/corMcpTest > obj/cov/test.log || { cat obj/cov/test.log; exit 1; }
	@for f in $(SOURCES); do                                                                                    \
	   { gcov -n -o obj/cov $$f; gcov -n -o obj/cov/test/$$(basename $$f .c)Test.o test/$$(basename $$f .c)Test.c; } 2> /dev/null | \
	   grep -A1 "^File '\(.*/\)\?$$f'" | sed -n "s!^Lines executed:\([0-9.]*\)% of \([0-9]*\)!\1 \2 $$f!p" |  \
	   sort -n | tail -1;                                                                                       \
	 done | sort -n | awk '{ hit += $$1 * $$2 / 100; all += $$2; printf "%6.1f %%  %4d  %s\n", $$1, $$2, $$3 }    \
	                       END { printf "%6.1f %%  %4d  all\n", 100 * hit / all, all }'

install: corMcp
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 755 corMcp $(DESTDIR)$(PREFIX)/bin/corMcp

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/corMcp

clean:
	rm -rf obj corMcp

FORCE:

.PHONY: all test unit-test test-san test-valgrind coverage install uninstall clean FORCE

-include $(DEPS)
