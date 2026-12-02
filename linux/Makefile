# LCDStats for Linux. Produces one statically linked program that needs no libraries on the target.
#
#   make                  x86_64            -> build/x86_64/lcdstats
#   make ARCH=arm64       arm64             -> build/arm64/lcdstats   (uses aarch64-linux-gnu-g++)
#   make dist             release tarballs for both -> dist/
#
# Needs g++ (and for arm64 on an x86 machine: g++-aarch64-linux-gnu).

ARCH ?= $(shell uname -m)
ifeq ($(ARCH),aarch64)
  override ARCH := arm64
endif
HOST := $(shell uname -m)
ifeq ($(ARCH),arm64)
  ifneq ($(HOST),aarch64)
    CROSS_COMPILE ?= aarch64-linux-gnu-
  endif
endif
ifeq ($(ARCH),x86_64)
  ifneq ($(HOST),x86_64)
    CROSS_COMPILE ?= x86_64-linux-gnu-
  endif
endif

CC := $(CROSS_COMPILE)gcc
CXX := $(CROSS_COMPILE)g++
STRIP := $(CROSS_COMPILE)strip
CFLAGS := -O2 -Wall -D_DEFAULT_SOURCE -pthread -Ilcdapi
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -pthread -Ilcdapi
LDFLAGS := -static -pthread

BUILD := build/$(ARCH)
OBJ := $(addprefix $(BUILD)/,main.o ui.o stats.o canvas.o settings.o common.o 3dxlinuxlcd.o)
VERSION := $(shell sed -n 's/.*VER_STR "\([^"]*\)".*/\1/p' ../cpp/version.h)

all: $(BUILD)/lcdstats

$(BUILD)/lcdstats: $(OBJ)
	$(CXX) $(LDFLAGS) $^ -o $@
	$(STRIP) $@

$(BUILD)/%.o: %.cpp *.h lcdapi/*.h ../cpp/version.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/3dxlinuxlcd.o: lcdapi/3dxlinuxlcd.c lcdapi/*.h | $(BUILD)
	$(CC) $(CFLAGS) -std=c11 -c $< -o $@

$(BUILD):
	mkdir -p $@

package: $(BUILD)/lcdstats
	rm -rf dist/lcdstats-$(VERSION)-linux-$(ARCH)
	mkdir -p dist/lcdstats-$(VERSION)-linux-$(ARCH)
	cp $(BUILD)/lcdstats install.sh FONT-LICENSE.txt dist/lcdstats-$(VERSION)-linux-$(ARCH)/
	chmod 755 dist/lcdstats-$(VERSION)-linux-$(ARCH)/lcdstats dist/lcdstats-$(VERSION)-linux-$(ARCH)/install.sh
	tar -C dist -czf dist/lcdstats-$(VERSION)-linux-$(ARCH).tar.gz lcdstats-$(VERSION)-linux-$(ARCH)

dist:
	$(MAKE) package ARCH=x86_64
	$(MAKE) package ARCH=arm64

clean:
	rm -rf build dist

.PHONY: all package dist clean
