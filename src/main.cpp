// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 TimeLincoln
//
// touch-keyboard-plus-swipe: swipe typing for the Touch Keyboard Plus GNOME Shell extension.
//
// A single self-contained program: the FUTO Swipe models and the English word list are built into it and unpacked
// into the user's cache directory on first use. The extension starts it and talks to it over stdin/stdout, one
// request per line, fields separated by tabs (see PROTOCOL in README.md).
//
// Powered by FUTO Swipe.

#include <swipe_decoder/engine.hpp>
#include <swipe_decoder/layout.hpp>
#include <swipe_decoder/trie.hpp>

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "embedded.h"

namespace sd = swipe_decoder;

static constexpr int PROTOCOL_VERSION = 1;
static constexpr size_t MAX_POINTS = 2000;
static constexpr size_t MAX_LINE = 256 * 1024;

static std::vector<std::string> split(const std::string &s, char sep) {
    std::vector<std::string> out;
    std::string cur;
    std::istringstream in(s);
    while (std::getline(in, cur, sep))
        out.push_back(cur);
    if (!s.empty() && s.back() == sep)
        out.emplace_back();
    return out;
}

static bool make_dirs(const std::string &path) {
    for (size_t i = 1; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == '/') {
            std::string part = path.substr(0, i);
            if (mkdir(part.c_str(), 0700) != 0 && errno != EEXIST)
                return false;
        }
    }
    return true;
}

static bool write_file(const std::string &path, const unsigned char *data, size_t size) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char *>(data), static_cast<std::streamsize>(size));
    return static_cast<bool>(f);
}

// Unpacks the built-in files into $XDG_CACHE_HOME/touch-keyboard-plus-swipe/<build id>/ (once per build), since
// ExecuTorch and the word-list loader read from paths. Returns that directory, or "" on failure.
static std::string unpack_models() {
    std::string base;
    if (const char *cache = std::getenv("XDG_CACHE_HOME"); cache && *cache)
        base = cache;
    else if (const char *home = std::getenv("HOME"); home && *home)
        base = std::string(home) + "/.cache";
    else
        return "";
    const std::string dir = base + "/touch-keyboard-plus-swipe/" + EMBEDDED_ID;
    const std::string done = dir + "/.complete";
    struct stat st{};
    if (stat(done.c_str(), &st) == 0)
        return dir;

    // Unpack into a private directory, then rename it into place, so a half-written set is never used
    const std::string tmp = dir + ".tmp-" + std::to_string(getpid());
    for (size_t i = 0; i < EMBEDDED_COUNT; ++i) {
        const EmbeddedFile &file = EMBEDDED_FILES[i];
        const std::string path = tmp + "/" + file.name;
        if (!make_dirs(path.substr(0, path.rfind('/'))) || !write_file(path, file.data, file.size()))
            return "";
    }
    if (!write_file(tmp + "/.complete", nullptr, 0))
        return "";
    if (rename(tmp.c_str(), dir.c_str()) != 0) {
        // Another instance unpacked it first
        std::string cleanup = "rm -rf '" + tmp + "'";
        if (std::system(cleanup.c_str()) != 0) {}
        if (stat(done.c_str(), &st) != 0)
            return "";
    }
    return dir;
}

// "LAYOUT\t<letter> <cx> <cy>\t..." with centers normalized to the letter area (0..1)
static std::optional<sd::KeyboardLayout> parse_layout(const std::vector<std::string> &fields, std::string &error) {
    struct Key { std::string letter; int cp; float cx, cy; };
    std::vector<Key> keys;
    for (size_t i = 1; i < fields.size(); ++i) {
        std::istringstream in(fields[i]);
        std::string letter;
        float cx, cy;
        if (!(in >> letter >> cx >> cy) || letter.empty()) {
            error = "bad key: " + fields[i];
            return std::nullopt;
        }
        std::vector<int> cps = sd::utf8_to_codepoints(letter);
        if (cps.size() != 1) {
            error = "a key must be one character: " + letter;
            return std::nullopt;
        }
        keys.push_back({letter, cps[0], cx, cy});
    }
    // The paired decoder model expects the keys in alphabetical order, as in FUTO's own layouts
    std::sort(keys.begin(), keys.end(), [](const Key &a, const Key &b) { return a.cp < b.cp; });
    sd::KeyboardLayout layout;
    for (const Key &key : keys) {
        layout.letters += key.letter;
        layout.code_points.push_back(key.cp);
        layout.key_cx.push_back(key.cx);
        layout.key_cy.push_back(key.cy);
    }
    layout.num_keys = static_cast<int>(layout.code_points.size());
    if (layout.num_keys < 2) {
        error = "no keys";
        return std::nullopt;
    }
    layout.build_index();
    if (static_cast<int>(layout.codepoint_to_idx.size()) != layout.num_keys) {
        error = "duplicate letters";
        return std::nullopt;
    }
    return layout;
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--version") {
            std::printf("touch-keyboard-plus-swipe %s (protocol %d)\nPowered by FUTO Swipe\n", HELPER_VERSION,
                PROTOCOL_VERSION);
            return 0;
        }
        if (arg == "--help") {
            std::printf("Swipe typing helper for the Touch Keyboard Plus GNOME Shell extension.\n"
                        "Started by the extension; reads requests on stdin. See README.md.\n");
            return 0;
        }
    }

    const std::string dir = unpack_models();
    if (dir.empty()) {
        std::printf("ERROR\tcannot unpack the models into the cache directory\n");
        return 1;
    }

    auto trie = sd::load_trie_simple(dir + "/en.combined");
    if (!trie) {
        std::printf("ERROR\tcannot load the word list\n");
        return 1;
    }

    sd::SwipeEngine engine;
    sd::SwipeEngine::Config cfg;
    cfg.encoder_path = dir + "/honorable_sturgeon/model_fp32.pte";
    cfg.decoder_path = dir + "/magic_macaw/model_fp32.pte";
    cfg.lm_model_path = dir + "/chosen_planarian/context_lm.pte";
    cfg.lm_vocab_path = dir + "/chosen_planarian/vocab.txt";
    cfg.scoring_path = dir + "/scoring.json";  // the scoring that matches these models
    cfg.layout = sd::default_en_qwerty();
    cfg.dictionaries = {trie->itrie()};
    cfg.top_k = 5;
    if (!engine.init(cfg)) {
        std::printf("ERROR\tcannot load the models\n");
        return 1;
    }

    std::printf("READY\t%d\t%s\n", PROTOCOL_VERSION, HELPER_VERSION);
    std::fflush(stdout);

    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.size() > MAX_LINE) {
            std::printf("ERROR\trequest too long\n");
            std::fflush(stdout);
            continue;
        }
        const std::vector<std::string> fields = split(line, '\t');
        const std::string &cmd = fields.empty() ? line : fields[0];

        if (cmd == "QUIT") {
            break;
        } else if (cmd == "PING") {
            std::printf("PONG\n");
        } else if (cmd == "LAYOUT") {
            std::string error;
            auto layout = parse_layout(fields, error);
            if (!layout) {
                std::printf("ERROR\t%s\n", error.c_str());
            } else {
                sd::SwipeEngine::Mode mode;
                mode.layout = *layout;
                if (engine.setMode(mode))
                    std::printf("OK\n");
                else
                    std::printf("ERROR\tlayout rejected\n");
            }
        } else if (cmd == "SWIPE") {
            // SWIPE \t <previous words, space separated> \t <x,y,t> <x,y,t> ...
            if (fields.size() < 3) {
                std::printf("ERROR\tusage: SWIPE<TAB>context<TAB>points\n");
            } else {
                std::vector<std::string> context;
                std::istringstream cin_ctx(fields[1]);
                for (std::string w; cin_ctx >> w;)
                    context.push_back(w);
                std::vector<float> xs, ys, ts;
                std::istringstream pts(fields[2]);
                bool ok = true;
                for (std::string p; pts >> p && xs.size() < MAX_POINTS;) {
                    float x, y, t;
                    if (std::sscanf(p.c_str(), "%f,%f,%f", &x, &y, &t) != 3) {
                        ok = false;
                        break;
                    }
                    xs.push_back(x);
                    ys.push_back(y);
                    ts.push_back(t);
                }
                if (!ok || xs.size() < 2) {
                    std::printf("ERROR\tbad points\n");
                } else {
                    auto words = engine.recognize(xs.data(), ys.data(), ts.data(), xs.size(), context);
                    std::string out = "WORDS";
                    for (const auto &w : words)
                        out += "\t" + w.word;
                    std::printf("%s\n", out.c_str());
                }
            }
        } else {
            std::printf("ERROR\tunknown request\n");
        }
        std::fflush(stdout);
    }
    return 0;
}
