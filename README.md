# Touch Keyboard Plus: swipe typing helper

Swipe typing for the [Touch Keyboard Plus](https://github.com/TimeLincoln/gnome-shell-extension-touch-keyboard-plus)
GNOME Shell extension. **Powered by FUTO Swipe.**

The extension works without this helper. When the helper is installed, the extension adds a **Swipe typing**
setting: slide your finger across the letters of a word and lift it to type the word, with alternatives in the
strip above the keyboard.

It is a separate program because extensions.gnome.org does not accept extensions with compiled code, and because
the swipe decoder (FUTO's [swipe library](https://gitlab.futo.org/keyboard/swipe-library)) is C++.

## Install

Download the file for your processor from the [releases](../../releases): `touch-keyboard-plus-swipe-x86_64`
for most PCs, or `touch-keyboard-plus-swipe-aarch64` for 64-bit ARM devices (`uname -m` prints which one you have).
Put it where the extension looks for it:

```bash
install -Dm755 touch-keyboard-plus-swipe-$(uname -m) ~/.local/share/touch-keyboard-plus/touch-keyboard-plus-swipe
```

That is all: one file, no dependencies beyond the C library. The extension finds it the next time the keyboard
opens. To remove it, delete the file (and `~/.cache/touch-keyboard-plus-swipe`, where it unpacks its models).

The extension also looks for `touch-keyboard-plus-swipe` in `/usr/local/bin` and `/usr/bin`, for distribution
packages.

## Build from source

Instead of downloading the release file, you can build it yourself. One script checks the tools, fetches the
sources, builds, tests and installs it for your user (no root):

```bash
curl -fsSLO https://raw.githubusercontent.com/TimeLincoln/touch-keyboard-plus-swipe/main/scripts/build-from-source.sh
sh build-from-source.sh
```

or, from a checkout, `scripts/build-from-source.sh`. It needs git, curl, a C++ compiler, make and Python 3 (with
venv); if one is missing it says how to install it on Arch/Manjaro, Debian/Ubuntu, Fedora and openSUSE. The first
build compiles ExecuTorch (PyTorch's on-device runtime): about 10 minutes and 3 GB of disk space. Options:
`--src DIR` (where to clone, default `~/.local/src/touch-keyboard-plus-swipe`), `--dest DIR`, `--jobs N`,
`--no-install`.

The same by hand:

```bash
git clone --recursive https://github.com/TimeLincoln/touch-keyboard-plus-swipe
cd touch-keyboard-plus-swipe
make            # downloads the models (checksums verified) and builds build/touch-keyboard-plus-swipe
make check      # decodes a few synthetic swipes
make install    # copies it to ~/.local/share/touch-keyboard-plus/
make uninstall  # removes it and its unpacked models
```

**Arch and Manjaro:** `packaging/arch/PKGBUILD` builds a package that installs it as
`/usr/bin/touch-keyboard-plus-swipe` (`cd packaging/arch && makepkg -si`).

## What is inside

- FUTO's swipe decoder library, with ExecuTorch, linked in statically.
- The FUTO Swipe models: the layout-independent encoder (`honorable_sturgeon`), the English QWERTY decoder
  (`magic_macaw`) and the English context language model (`chosen_planarian`), from
  [futo-org/futo-swipe](https://huggingface.co/futo-org/futo-swipe).
- The English word list from the Android Open Source Project's keyboard (`en_US_wordlist.combined`).

On first start these files are unpacked into `~/.cache/touch-keyboard-plus-swipe/<build id>/`.

## Protocol

The extension starts the program and exchanges one line per request over stdin/stdout, fields separated by tabs.
The program answers `READY<TAB>1<TAB><version>` once loaded (`1` is the protocol version).

| Request | Answer |
|---|---|
| `LAYOUT<TAB><letter> <cx> <cy><TAB>...` | `OK`, or `ERROR<TAB><message>` |
| `SWIPE<TAB><previous words><TAB><x>,<y>,<t> <x>,<y>,<t> ...` | `WORDS<TAB><word><TAB>...` (best first) |
| `RANK<TAB><word><TAB><candidate><TAB>...` | `WORDS<TAB><word><TAB>...` (best first) |
| `PING` | `PONG` |
| `QUIT` | exits |

Coordinates are normalized to the letter area of the keyboard (0 to 1, from the top-left of the first letter row
to the bottom-right of the last); `t` is milliseconds since the swipe started. Keys may be sent in any order.
Previous words (space separated, may be empty) let the language model rank the candidates. Words the decoder returns
without an apostrophe get the word list's spelling (dont: don't).

`RANK` orders spelling suggestions for a word the user went back to (the extension gets them from Enchant): the
user's own past corrections of that word first, then words they use often, then common words, with the contraction
added. The first two come from IBus Typing Booster's history, `~/.local/share/ibus-typing-booster/user.db`, which is
opened read-only and never changed.

For a correctly spelled word (in the word list), `RANK` also offers its other forms (jump: jumping, jumped, jumps)
and common words one letter away (pump), ranked the same way; the extension then sends no candidates of its own.

## Licenses

- This program and FUTO's swipe library: GNU GPL 3.0 or later (`LICENSE`).
- FUTO Swipe model weights: FUTO Model Weights License 1.0
  ([text](https://huggingface.co/futo-org/futo-swipe/blob/main/LICENSE.md)). It requires products using the
  models to show users that they are powered by "FUTO Swipe"; the extension shows this above the keyboard.
  This project is not affiliated with or endorsed by FUTO.
- AOSP English word list: Apache License 2.0.
- ExecuTorch: BSD 3-Clause.
- SQLite (built in, to read Typing Booster's history): public domain.
