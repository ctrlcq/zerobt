CC      = gcc
SRC     = $(wildcard src/*.c) vendor/cjson/cJSON.c
DEPS    = $(wildcard src/*.h) src/prelude.lua src/report.html
INC     = -Isrc -Ivendor -Ivendor/cjson
# keep -rdynamic so that luajits ffi can find the zb fns in the binary
LIBS    = -Lvendor/quickjs/build -lqjs -lm -lpthread -ldl $(shell pkg-config --cflags --libs luajit) -rdynamic
WARN    = -Wall -Wextra -Wno-unused-parameter

ZB_SRC_DIR = $(CURDIR)/src
INC    += -DZB_SRC_DIR=\"$(ZB_SRC_DIR)\"

VERSION = 0.1.0
INC    += -DZB_VERSION=\"$(VERSION)\"

PREFIX ?= /usr/local
HEADERS = src/zb.h src/broker.h src/data.h src/matching_engine.h src/trading_types.h src/config.h

# `make`        -> fast build:  ./zbt
# `make debug`  -> ASan build:  ./zbt-debug
# `make run`    -> build fast + run on data.bin

QJS     = vendor/quickjs/build/libqjs.a
DEPS   += $(QJS)

zbt: $(SRC) $(DEPS)
	$(CC) $(SRC) $(INC) $(LIBS) $(WARN) -O2 -DNDEBUG -o $@

zbt-debug: $(SRC) $(DEPS)
	$(CC) $(SRC) $(INC) $(LIBS) $(WARN) -O0 -g -fsanitize=address,undefined -o $@

debug: zbt-debug

test: $(SRC) $(DEPS) tests/engine_test.c
	$(CC) $(filter-out src/main.c, $(SRC)) tests/engine_test.c $(INC) $(LIBS) $(WARN) -O0 -g -fsanitize=address,undefined -o tests/engine_test
	./tests/engine_test

# build quickjs-ng once, the 1st time anything needs it
$(QJS):
	@test -f vendor/quickjs/CMakeLists.txt || { echo "vendor/quickjs is empty, run: git submodule update --init"; exit 1; }
	cmake -S vendor/quickjs -B vendor/quickjs/build -DCMAKE_BUILD_TYPE=Release
	cmake --build vendor/quickjs/build --target qjs -j

run: zbt
	./zbt data.bin strategy.lua

# installed zbt compiles strategies against the installed headers, so the repo can go away
install: ZB_SRC_DIR = $(PREFIX)/include/zerobt
install: $(SRC) $(DEPS)
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/include/zerobt
	install -m 644 $(HEADERS) $(DESTDIR)$(PREFIX)/include/zerobt
	$(CC) $(SRC) $(INC) $(LIBS) $(WARN) -O2 -DNDEBUG -o $(DESTDIR)$(PREFIX)/bin/zbt

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/zbt
	rm -rf $(DESTDIR)$(PREFIX)/include/zerobt

clean:
	rm -f zbt zbt-debug a.out tests/engine_test

.PHONY: debug run clean test install uninstall
