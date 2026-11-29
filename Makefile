# SPDX-License-Identifier: GPL-3.0-or-later
# make            build build/touch-keyboard-plus-swipe (first run builds ExecuTorch: ~10 minutes)
# make install    copy it to ~/.local/share/touch-keyboard-plus/ (where the extension looks)
LIB  := third_party/swipe-library
JOBS ?= $(shell nproc)
DEST ?= $(HOME)/.local/share/touch-keyboard-plus

all: build/touch-keyboard-plus-swipe

models/en.combined:
	scripts/fetch-models.sh

$(LIB)/third_party/executorch/cmake-out-host/libexecutorch.a:
	$(MAKE) -C $(LIB) third_party/executorch/cmake-out-host/libexecutorch.a JOBS=$(JOBS)

build/touch-keyboard-plus-swipe: models/en.combined $(LIB)/third_party/executorch/cmake-out-host/libexecutorch.a \
		CMakeLists.txt src/main.cpp
	cmake -B build -DCMAKE_BUILD_TYPE=Release .
	cmake --build build -j$(JOBS) --target touch-keyboard-plus-swipe

install: build/touch-keyboard-plus-swipe
	install -Dm755 build/touch-keyboard-plus-swipe $(DEST)/touch-keyboard-plus-swipe

clean:
	rm -rf build

.PHONY: all install clean
