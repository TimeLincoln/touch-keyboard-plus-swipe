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
#include <unordered_map>
#include <sstream>
#include <string>
#include <vector>

#include <sqlite3.h>

#include "embedded.h"

namespace sd = swipe_decoder;

static constexpr int PROTOCOL_VERSION = 1;
static constexpr size_t MAX_POINTS = 2000;
static constexpr size_t MAX_LINE = 256 * 1024;
// For a correctly spelled word, from these frequencies (0-255): its other forms, and words one letter away
static constexpr int COMMON_FORM = 70;
static constexpr int COMMON_NEIGHBOR = 90;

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

/**
 * Words with apostrophes (don't, I'm, you're): the layout has no apostrophe key, so the decoder returns them without
 * it (dont, im, youre). This maps them back to the word list's spelling. Where the form without an apostrophe is a
 * word too (ill / I'll, its / it's, were / we're), both are kept, the more frequent first.
 */
class Contractions {
public:
    bool load(const std::string &path) {
        std::ifstream f(path);
        if (!f)
            return false;
        std::unordered_map<std::string, std::pair<std::string, int>> with;  // key -> (word, frequency)
        std::string line;
        while (std::getline(f, line)) {
            const size_t w = line.find(" word=");
            if (w == std::string::npos)
                continue;
            const size_t comma = line.find(',', w);
            const size_t fpos = line.find(",f=", w);
            if (comma == std::string::npos || fpos == std::string::npos)
                continue;
            const std::string word = line.substr(w + 6, comma - w - 6);
            const int freq = std::atoi(line.c_str() + fpos + 3);
            if (word.find('\'') == std::string::npos) {
                plain_[lower(word)] = std::max(plain_[lower(word)], freq);
                if (word == lower(word) && line.find("possibly_offensive=true") == std::string::npos &&
                    line.find("not_a_word=true") == std::string::npos)
                    common_[word] = freq;
                continue;
            }
            std::string key;
            for (char c : word)
                if (c != '\'')
                    key += c;
            key = lower(key);
            auto it = with.find(key);
            if (it == with.end() || it->second.second < freq)
                with[key] = {word, freq};
        }
        contractions_ = std::move(with);
        return true;
    }

    /** The contraction for a word typed without its apostrophe (dont: don't), or "". */
    std::string contraction(const std::string &word) const {
        auto it = contractions_.find(lower(word));
        return it == contractions_.end() ? std::string() : it->second.first;
    }

    /** How common a word is (0-255, from the word list), -1 if it is not in it. */
    int frequency(const std::string &word) const {
        auto it = plain_.find(lower(word));
        if (it != plain_.end())
            return it->second;
        auto c = contractions_.find(lower(word));
        if (c != contractions_.end() && lower(c->second.first) == lower(word))
            return c->second.second;
        for (const auto &[key, value] : contractions_)
            if (lower(value.first) == lower(word))
                return value.second;
        return -1;
    }

    std::vector<std::string> apply(const std::vector<std::string> &words, size_t limit) const {
        std::vector<std::string> out;
        auto add = [&out](const std::string &w) {
            if (std::find(out.begin(), out.end(), w) == out.end())
                out.push_back(w);
        };
        for (const std::string &w : words) {
            auto it = contractions_.find(lower(w));
            if (w.find('\'') != std::string::npos || it == contractions_.end()) {
                add(w);
                continue;
            }
            auto plain = plain_.find(lower(w));
            if (plain == plain_.end()) {
                add(it->second.first);
            } else if (it->second.second > plain->second) {
                add(it->second.first);
                add(w);
            } else {
                add(w);
                add(it->second.first);
            }
        }
        if (out.size() > limit)
            out.resize(limit);
        return out;
    }

    /** How common a lowercase, inoffensive word is (0-255), -1 if it is not in the word list as one. */
    int plainFrequency(const std::string &word) const {
        auto it = common_.find(word);
        return it == common_.end() ? -1 : it->second;
    }

    static std::string lower(std::string s) {
        for (char &c : s)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }
private:
    std::unordered_map<std::string, std::pair<std::string, int>> contractions_;
    std::unordered_map<std::string, int> plain_;
    std::unordered_map<std::string, int> common_;
};

/**
 * Other forms of a word, spelled or not (jump: jumps, jumped, jumping; stopped: stop, stopping; tries: try, tried):
 * the caller keeps those in the word list.
 */
static std::vector<std::string> inflections(const std::string &typed) {
    const std::string w = Contractions::lower(typed);
    std::vector<std::string> out;
    auto add = [&](const std::string &s) {
        if (s.size() > 1 && s != w && std::find(out.begin(), out.end(), s) == out.end())
            out.push_back(s);
    };
    auto ends = [](const std::string &s, const std::string &suffix) {
        return s.size() > suffix.size() + 1 && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
    };
    std::vector<std::string> bases{w};
    for (const std::string suffix : {"iest", "ies", "ied", "ier", "ing", "est", "ed", "er", "es", "ly", "s", "d"}) {
        if (!ends(w, suffix))
            continue;
        const std::string stem = w.substr(0, w.size() - suffix.size());
        if (suffix[0] == 'i' && suffix != "ing") {
            bases.push_back(stem + "y");
            continue;
        }
        bases.push_back(stem);
        bases.push_back(stem + "e");
        if (stem.size() > 2 && stem.back() == stem[stem.size() - 2])
            bases.push_back(stem.substr(0, stem.size() - 1));  // stopped: stop
    }
    static const char *suffixes[] = {"s", "es", "ed", "d", "ing", "er", "est", "ly"};
    for (const std::string &base : bases) {
        add(base);
        for (const char *suffix : suffixes)
            add(base + suffix);
        if (base.size() > 3 && base.back() == 'e')  // make: making (not the: thing)
            for (const char *suffix : {"ing", "ed", "er", "est"})
                add(base.substr(0, base.size() - 1) + suffix);
        if (base.size() > 2 && base.back() == 'y')
            for (const char *suffix : {"ies", "ied", "ier", "iest", "ily"})
                add(base.substr(0, base.size() - 1) + suffix);
        if (base.size() > 2 && std::strchr("aeiouwxy", base.back()) == nullptr)
            for (const char *suffix : {"ed", "ing", "er", "est"})
                add(base + base.back() + suffix);  // stop: stopped
    }
    return out;
}

/** Words one letter away (jump: pump, dump, jumpy), lowercase letters only. */
static std::vector<std::string> neighbors(const std::string &typed) {
    const std::string w = Contractions::lower(typed);
    std::vector<std::string> out;
    for (size_t i = 0; i <= w.size(); ++i) {
        if (i < w.size())
            out.push_back(w.substr(0, i) + w.substr(i + 1));  // deleted
        if (i + 1 < w.size())
            out.push_back(w.substr(0, i) + w[i + 1] + w[i] + w.substr(i + 2));  // swapped
        for (char c = 'a'; c <= 'z'; ++c) {
            if (i < w.size() && c != w[i])
                out.push_back(w.substr(0, i) + c + w.substr(i + 1));  // replaced
            out.push_back(w.substr(0, i) + c + w.substr(i));  // inserted
        }
    }
    return out;
}

/**
 * IBus Typing Booster's history (~/.local/share/ibus-typing-booster/user.db), read-only: what the user typed
 * (input_phrase) and what ended up in the text (phrase), with counts. Gives the user's own corrections and how often
 * they use a word.
 */
class BoosterHistory {
public:
    ~BoosterHistory() {
        if (db_)
            sqlite3_close(db_);
    }

    /** word -> count: what the user turned `typed` into before (single words). */
    std::unordered_map<std::string, int> corrections(const std::string &typed) {
        std::unordered_map<std::string, int> out;
        if (!open())
            return out;
        sqlite3_stmt *st = nullptr;
        if (sqlite3_prepare_v2(db_, "SELECT phrase, SUM(user_freq) FROM phrases WHERE lower(input_phrase) = lower(?) "
                                    "AND instr(phrase, ' ') = 0 AND lower(phrase) != lower(input_phrase) GROUP BY phrase",
                -1, &st, nullptr) != SQLITE_OK)
            return out;
        sqlite3_bind_text(st, 1, typed.c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(st) == SQLITE_ROW)
            out[reinterpret_cast<const char *>(sqlite3_column_text(st, 0))] = sqlite3_column_int(st, 1);
        sqlite3_finalize(st);
        return out;
    }

    /** How often the user has typed `word` (any case). */
    int uses(const std::string &word) {
        if (!open())
            return 0;
        sqlite3_stmt *st = nullptr;
        if (sqlite3_prepare_v2(db_, "SELECT COALESCE(SUM(user_freq), 0) FROM phrases WHERE lower(phrase) = lower(?)",
                -1, &st, nullptr) != SQLITE_OK)
            return 0;
        sqlite3_bind_text(st, 1, word.c_str(), -1, SQLITE_TRANSIENT);
        const int n = sqlite3_step(st) == SQLITE_ROW ? sqlite3_column_int(st, 0) : 0;
        sqlite3_finalize(st);
        return n;
    }

private:
    bool open() {
        if (db_)
            return true;
        const char *home = std::getenv("HOME");
        if (!home)
            return false;
        const std::string path = std::string(home) + "/.local/share/ibus-typing-booster/user.db";
        struct stat st{};
        if (stat(path.c_str(), &st) != 0)
            return false;
        if (sqlite3_open_v2(path.c_str(), &db_, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
            sqlite3_close(db_);
            db_ = nullptr;
            return false;
        }
        sqlite3_busy_timeout(db_, 200);
        return true;
    }

    sqlite3 *db_ = nullptr;
};

/**
 * Orders spelling suggestions for `word` (from the extension's spell checker): the user's own past corrections of it
 * first, then words they use often, then common words; the spell checker's order breaks ties. Adds the contraction
 * (dont: don't) and past corrections the spell checker did not offer.
 */
static std::vector<std::string> rank(const std::string &word, const std::vector<std::string> &candidates,
                                     const Contractions &contractions, BoosterHistory &history, size_t limit) {
    std::vector<std::string> all = candidates;
    const auto corrections = history.corrections(word);
    for (const auto &[w, n] : corrections)
        if (std::find(all.begin(), all.end(), w) == all.end())
            all.push_back(w);
    const std::string contraction = contractions.contraction(word);
    const bool isWord = contractions.frequency(word) >= 0;
    if (!contraction.empty() && std::find(all.begin(), all.end(), contraction) == all.end())
        all.insert(all.begin(), contraction);
    // A correctly spelled word: its other forms, and common words one letter away
    const std::vector<std::string> forms = isWord ? inflections(word) : std::vector<std::string>();
    auto isForm = [&forms](const std::string &w) {
        return std::find(forms.begin(), forms.end(), Contractions::lower(w)) != forms.end();
    };
    std::vector<std::string> near;
    if (isWord) {
        for (const std::string &w : forms)
            if (contractions.plainFrequency(w) >= COMMON_FORM)
                near.push_back(w);
        for (const std::string &w : neighbors(word))
            if (contractions.plainFrequency(w) >= COMMON_NEIGHBOR && w.size() > 1)
                near.push_back(w);
    }
    for (const std::string &w : near)
        if (std::find(all.begin(), all.end(), w) == all.end())
            all.push_back(w);

    struct Scored { std::string word; double score; size_t order; };
    std::vector<Scored> scored;
    for (size_t i = 0; i < all.size(); ++i) {
        const std::string &w = all[i];
        if (Contractions::lower(w) == Contractions::lower(word) && w.find(' ') == std::string::npos &&
            w.find('\'') == std::string::npos)
            continue;  // the word itself
        double score = 0;
        auto c = corrections.find(w);
        if (c != corrections.end())
            score += 1e6 * c->second;
        if (w == contraction && !isWord)
            score += 5e5;  // typed without the apostrophe: it is what was meant
        score += 1e3 * history.uses(w);
        score += std::max(0, contractions.frequency(w));
        if (i < candidates.size())
            score += 40.0 * std::max<int>(0, 6 - static_cast<int>(i));  // the spell checker's closest matches
        if (isForm(w))
            score += 150;  // another form of the word: more likely meant than a word one letter away

        scored.push_back({w, score, i});
    }
    std::stable_sort(scored.begin(), scored.end(), [](const Scored &a, const Scored &b) {
        return a.score != b.score ? a.score > b.score : a.order < b.order;
    });
    std::vector<std::string> out;
    for (const auto &s : scored) {
        if (out.size() >= limit)
            break;
        out.push_back(s.word);
    }
    return out;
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

    Contractions contractions;
    contractions.load(dir + "/en.combined");
    BoosterHistory history;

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
        } else if (cmd == "RANK") {
            // RANK \t <word> \t <candidate> \t <candidate> ...
            if (fields.size() < 2 || fields[1].empty()) {
                std::printf("ERROR\tusage: RANK<TAB>word<TAB>candidates...\n");
            } else {
                std::vector<std::string> candidates(fields.begin() + 2, fields.end());
                candidates.erase(std::remove(candidates.begin(), candidates.end(), std::string()), candidates.end());
                std::string out = "WORDS";
                for (const auto &w : rank(fields[1], candidates, contractions, history, 5))
                    out += "\t" + w;
                std::printf("%s\n", out.c_str());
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
                    std::vector<std::string> found;
                    for (const auto &w : words)
                        found.push_back(w.word);
                    std::string out = "WORDS";
                    for (const auto &w : contractions.apply(found, found.size() + 1))
                        out += "\t" + w;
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
