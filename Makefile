CC ?= cc
VERSION := $(shell cat VERSION)
export VERSION
PKGS = gtk+-3.0 libpulse-simple libcurl
CPPFLAGS += -D_GNU_SOURCE -DVERSION='"$(VERSION)"' -isystem build/include $(shell pkg-config --cflags $(PKGS))
CFLAGS ?= -O2 -g
CFLAGS += -std=c17 -Wall -Wextra -Wformat=2 -Werror=implicit-function-declaration -fstack-protector-strong -fPIE
LDFLAGS += -pie -Wl,-z,now,-z,relro -Wl,-rpath,'$$ORIGIN/lib' -Lbuild/lib
LDLIBS := $(shell pkg-config --libs $(PKGS)) -lm -lllama -lggml -lggml-base -lsherpa-onnx-c-api
SRC := $(wildcard src/*.c)
OBJECTS := $(patsubst src/%.c,build/%.o,$(SRC))

all: build/nino-assistant
build/.ready: scripts/deps.sh
	sh $<
build/%.o: src/%.c src/nino.h VERSION build/.ready
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@
build/nino-assistant: $(OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)
build/tests: tests/test.c $(filter-out build/main.o build/ui.o,$(OBJECTS))
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)
check: all build/tests
	build/tests
	build/nino-assistant --version
	build/nino-assistant --ask "What is using the most memory?"
package: all
	sh packaging/build.sh
check-packages:
	sh tests/packages.sh
clean:
	rm -rf build dist
.PHONY: all check package check-packages clean
