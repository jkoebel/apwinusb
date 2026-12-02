# Build the APWIN 2.24 apio.dll shim and its probe tool for 32-bit Windows.
#
#   make            build dist/apio.dll and dist/apio_probe.exe
#   make test       build the tests and run them: under Wine on Linux,
#                   natively in an MSYS2 shell on Windows (test/run_tests.sh)
#   make release    build/apwinusb-$(VERSION).zip: the shim, its ini, the
#                   probe, README.md and LICENSE. No AP files.
#   make clean
#
# Needs mingw-w64 for i686 (Debian/Ubuntu: gcc-mingw-w64-i686). On Windows,
# MSYS2's mingw32 shell works with CROSS= (empty).

CROSS   ?= i686-w64-mingw32-
CC      := $(CROSS)gcc
WINDRES := $(CROSS)windres
CFLAGS  := -O2 -Wall -Wextra -Wno-unused-parameter -std=gnu99 -ffile-prefix-map=$(CURDIR)=.
# No timestamp in the PE header, so the same source builds the same bytes.
LDFLAGS := -static-libgcc -s -Wl,--enable-stdcall-fixup -Wl,--no-insert-timestamp

DIST  := dist
BUILD := build
VERSION := 0.2.1
RELEASE := $(BUILD)/apwinusb-$(VERSION)
# README.md and LICENSE for the zip, from the repository root.
DOCDIR  := $(firstword $(wildcard public) ..)

all: $(DIST)/apio.dll $(DIST)/apio_probe.exe $(DIST)/apio_shim.ini $(DIST)/SHA256SUMS

$(BUILD) $(DIST):
	mkdir -p $@

$(BUILD)/apio_shim_rc.o: src/apio_shim.rc | $(BUILD)
	$(WINDRES) -O coff -o $@ $<

$(DIST)/apio.dll: src/apio_shim.c src/apio.def $(BUILD)/apio_shim_rc.o | $(DIST)
	$(CC) $(CFLAGS) -shared -o $@ src/apio_shim.c src/apio.def $(BUILD)/apio_shim_rc.o $(LDFLAGS)

$(DIST)/apio_probe.exe: src/apio_probe.c | $(DIST)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

# Windows line endings for the copy that goes next to the DLL.
$(DIST)/apio_shim.ini: apio_shim.ini | $(DIST)
	sed 's/$$/\r/' $< > $@

$(DIST)/SHA256SUMS: $(DIST)/apio.dll $(DIST)/apio_probe.exe $(DIST)/apio_shim.ini
	cd $(DIST) && sha256sum apio.dll apio_probe.exe apio_shim.ini > SHA256SUMS

# Tests ---------------------------------------------------------------

$(BUILD)/mock/apio_usb.dll: test/mock_ats.c test/mock_ats.def | $(BUILD)
	mkdir -p $(BUILD)/mock
	$(CC) $(CFLAGS) -shared -o $@ test/mock_ats.c test/mock_ats.def $(LDFLAGS)

$(BUILD)/test_shim.exe: test/test_shim.c | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

$(BUILD)/test_s1dll.exe: test/test_s1dll.c | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

test: all $(BUILD)/mock/apio_usb.dll $(BUILD)/test_shim.exe $(BUILD)/test_s1dll.exe
	sh test/run_tests.sh

# Release zip -----------------------------------------------------------

release: all
	grep -q '"$(VERSION)"' src/apio_shim.c || { echo "SHIM_VERSION is not $(VERSION)"; exit 1; }
	grep -q '"$(VERSION)"' src/apio_shim.rc || { echo "the version resource is not $(VERSION)"; exit 1; }
	rm -rf $(RELEASE) $(RELEASE).zip
	mkdir -p $(RELEASE)
	cp $(DIST)/apio.dll $(DIST)/apio_probe.exe $(DIST)/apio_shim.ini $(RELEASE)/
	sed 's/\r*$$/\r/' $(DOCDIR)/README.md > $(RELEASE)/README.md
	sed 's/\r*$$/\r/' $(DOCDIR)/LICENSE > $(RELEASE)/LICENSE
	cd $(BUILD) && zip -q -X -r apwinusb-$(VERSION).zip apwinusb-$(VERSION)
	unzip -l $(RELEASE).zip

clean:
	rm -rf $(BUILD)

.PHONY: all test release clean
