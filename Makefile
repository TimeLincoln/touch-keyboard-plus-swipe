# SPDX-License-Identifier: GPL-3.0-or-later
# make            build build/touch-keyboard-plus-swipe (first run builds ExecuTorch: ~10 minutes)
# make install    copy it to ~/.local/share/touch-keyboard-plus/ (where the extension looks; DEST=... to change)
# make check      decode a few synthetic swipes
# make uninstall  remove it and its unpacked models
LIB  := third_party/swipe-library
JOBS ?= $(shell nproc)
DEST ?= $(HOME)/.local/share/touch-keyboard-plus
# The ExecuTorch build sets up a recent CMake in its own Python environment; use it, so the system's may be older
CMAKE = $(if $(wildcard $(LIB)/.venv/bin/cmake),$(LIB)/.venv/bin/cmake,cmake)

all: build/touch-keyboard-plus-swipe

models/en.combined:
	scripts/fetch-models.sh

$(LIB)/third_party/executorch/cmake-out-host/libexecutorch.a:
	$(MAKE) -C $(LIB) third_party/executorch/cmake-out-host/libexecutorch.a JOBS=$(JOBS)

build/touch-keyboard-plus-swipe: models/en.combined $(LIB)/third_party/executorch/cmake-out-host/libexecutorch.a \
		CMakeLists.txt src/main.cpp
	$(CMAKE) -B build -DCMAKE_BUILD_TYPE=Release .
	$(CMAKE) --build build -j$(JOBS) --target touch-keyboard-plus-swipe

install: build/touch-keyboard-plus-swipe
	install -Dm755 build/touch-keyboard-plus-swipe $(DEST)/touch-keyboard-plus-swipe

uninstall:
	rm -f $(DEST)/touch-keyboard-plus-swipe
	rm -rf $${XDG_CACHE_HOME:-$(HOME)/.cache}/touch-keyboard-plus-swipe

check: build/touch-keyboard-plus-swipe
	python3 scripts/selftest.py build/touch-keyboard-plus-swipe

clean:
	rm -rf build

.PHONY: all install uninstall check clean
