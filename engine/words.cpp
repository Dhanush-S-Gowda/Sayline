#include "words.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <set>
#include <sstream>
#include "gap_search.h"
#ifdef _WIN32
// Flite's headers include <windows.h>: keep its min/max macros out, and include
// it here so that it does not land inside extern "C".
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
extern "C" {
#include "flite.h"
#include "cst_lexicon.h"
cst_lexicon *cmu_lex_init(void);
}

namespace sayline {
namespace {
constexpr int kLeft = 30, kRight = 4;  // words the model sees before and after
std::string lower(std::string s) { for (char &c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
// Remove any of `marks` (UTF-8 strings) from the start or the end.
std::string strip(std::string s, const std::vector<std::string> &marks, bool front) {
    for (bool again = true; again && !s.empty();) {
        again = false;
        for (const auto &m : marks) {
            if (s.size() < m.size() || s.compare(front ? 0 : s.size() - m.size(), m.size(), m) != 0) continue;
            s.erase(front ? 0 : s.size() - m.size(), m.size());
            again = true;
        }
    }
    return s;
}

void lookup(const std::string &word, Phones &out) {
    static cst_lexicon *lexicon = cmu_lex_init();
    cst_val *found = lex_lookup(lexicon, word.c_str(), nullptr, nullptr);
    for (const cst_val *v = found; v; v = val_cdr(v)) {
        std::string p = val_string(val_car(v));
        while (!p.empty() && p.back() >= '0' && p.back() <= '9') p.pop_back();  // stress
        out.push_back(p);
    }
    delete_val(found);
}
}  // namespace

Phones phones(const std::string &text) {
    Phones out;
    for (const auto &raw : splitWords(lower(text))) {
        std::string w;
        for (char c : raw) if ((c >= 'a' && c <= 'z') || c == '\'') w += c;
        if (w.empty()) { for (char c : raw) out.push_back(std::string(1, c)); continue; }
        // No vowel: spelled out, like STT.
        if (w.find_first_of("aeiouy") == std::string::npos) {
            static const std::map<char, Phones> names{
                {'b', {"b", "iy"}}, {'c', {"s", "iy"}}, {'d', {"d", "iy"}}, {'f', {"eh", "f"}}, {'g', {"jh", "iy"}},
                {'h', {"ey", "ch"}}, {'j', {"jh", "ey"}}, {'k', {"k", "ey"}}, {'l', {"eh", "l"}}, {'m', {"eh", "m"}},
                {'n', {"eh", "n"}}, {'p', {"p", "iy"}}, {'q', {"k", "y", "uw"}}, {'r', {"aa", "r"}}, {'s', {"eh", "s"}},
                {'t', {"t", "iy"}}, {'v', {"v", "iy"}}, {'w', {"d", "ah", "b", "ax", "l", "y", "uw"}},
                {'x', {"eh", "k", "s"}}, {'z', {"z", "iy"}}};
            for (char c : w) if (const auto it = names.find(c); it != names.end()) out.insert(out.end(), it->second.begin(), it->second.end());
        } else lookup(w, out);
    }
    return out;
}
double soundDistance(const Phones &a, const Phones &b) {
    static const std::set<std::string> vowels{"aa", "ae", "ah", "ao", "aw", "ax", "ay", "eh", "er", "ey", "ih", "iy", "ow", "oy", "uh", "uw", "axr", "ix"};
    if (a.empty() || b.empty()) return 1;
    std::vector<double> row(b.size() + 1);
    for (size_t j = 0; j < row.size(); ++j) row[j] = double(j);
    for (size_t i = 1; i <= a.size(); ++i) {
        double diagonal = row[0];
        row[0] = double(i);
        for (size_t j = 1; j <= b.size(); ++j) {
            const double change = a[i - 1] == b[j - 1] ? 0 : vowels.count(a[i - 1]) && vowels.count(b[j - 1]) ? 0.5 : 1;
            const double value = std::min({row[j] + 1, row[j - 1] + 1, diagonal + change});
            diagonal = row[j];
            row[j] = value;
        }
    }
    return row.back() / double(std::max(a.size(), b.size()));
}
std::vector<std::string> limitWords(const std::vector<std::string> &entries, int *ignored) {
    if (ignored) *ignored = 0;
    std::vector<std::string> out;
    for (const auto &w : entries) {
        if (w.empty() || std::find(out.begin(), out.end(), w) != out.end()) continue;
        const size_t most = w.find(" = ") == std::string::npos ? kMaxListedBytes : 2 * kMaxListedBytes + 3;
        if (out.size() < kMaxListed && w.size() <= most) out.push_back(w);
        else if (ignored) ++*ignored;
    }
    return out;
}
std::vector<std::string> parseWordList(const std::string &text, int *ignored) {
    std::vector<std::string> entries;
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        line = joinWords(splitWords(line));
        if (line.empty() || line[0] != '#') entries.push_back(line);
    }
    return limitWords(entries, ignored);
}
std::vector<std::string> listedWords(const std::vector<std::string> &entries, std::vector<Correction> *corrections) {
    std::vector<std::string> names;
    const auto add = [&](const std::string &w) {
        if (std::find(names.begin(), names.end(), w) == names.end()) names.push_back(w);
    };
    for (const auto &entry : entries) {
        const auto line = " " + joinWords(splitWords(entry)) + " ";
        const auto at = line.find(" = ");
        if (at == std::string::npos) { if (line.size() > 2) add(entry); continue; }
        const auto heard = splitWords(lower(line.substr(0, at)));
        const auto written = joinWords(splitWords(line.substr(at + 3)));
        if (heard.empty() || heard.size() > kMaxHeardWords || written.empty()) continue;  // half a line
        if (corrections) corrections->push_back({heard, written});
        if (std::any_of(written.begin(), written.end(), [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }))
            add(written);
    }
    return names;
}
std::string applyCorrections(const std::string &text, const std::vector<Correction> &corrections) {
    static const std::vector<std::string> lead{"\"", "'", "“", "‘", "(", "[", "{", "«", "¿", "¡"};
    static const std::vector<std::string> trail{".", ",", "!", "?", ";", ":", "\"", "'", "”", "’", ")", "]", "}", "»", "…"};
    if (corrections.empty()) return text;
    struct Word { size_t start, from, to, end; };  // the word is [start, end), without punctuation [from, to)
    std::vector<Word> words;
    for (size_t i = 0; i < text.size();) {
        if (std::isspace((unsigned char)text[i])) { ++i; continue; }
        size_t end = i;
        while (end < text.size() && !std::isspace((unsigned char)text[end])) ++end;
        const auto raw = text.substr(i, end - i);
        const auto front = raw.size() - strip(raw, lead, true).size();
        const auto bare = strip(raw.substr(front), trail, false);
        words.push_back({i, i + front, i + front + bare.size(), end});
        i = end;
    }
    const auto core = [&](size_t i) { return text.substr(words[i].from, words[i].to - words[i].from); };
    std::string out;
    size_t copied = 0;
    for (size_t i = 0; i < words.size();) {
        const Correction *best = nullptr;
        std::string possessive;
        for (const auto &c : corrections) {
            const size_t n = c.heard.size();
            if ((best && n <= best->heard.size()) || i + n > words.size()) continue;
            size_t k = 0;
            for (; k < n; ++k) {
                const auto word = lower(core(i + k)), bare = k + 1 < n ? word : withoutPossessive(word);
                if (word != c.heard[k] && bare != c.heard[k]) break;
                // Punctuation or a line break between two words ends the phrase.
                if (k && (words[i + k - 1].to != words[i + k - 1].end || words[i + k].from != words[i + k].start
                          || text.find('\n', words[i + k - 1].end) < words[i + k].start)) break;
            }
            if (k < n) continue;
            const auto last = core(i + n - 1);
            best = &c;
            possessive = lower(last) == c.heard[n - 1] ? "" : last.substr(withoutPossessive(last).size());
        }
        if (!best) { ++i; continue; }
        auto written = best->written;
        // Ordinary words take the capital of what was heard.
        const auto isUpper = [](char c) { return c >= 'A' && c <= 'Z'; };
        if (std::none_of(written.begin(), written.end(), isUpper) && isUpper(text[words[i].from])) capitalize(written);
        const size_t last = i + best->heard.size() - 1;
        out += text.substr(copied, words[i].from - copied) + written + possessive;
        copied = words[last].to;
        i = last + 1;
    }
    return out + text.substr(copied);
}
std::string applyCorrections(const std::string &text, const std::vector<std::string> &entries) {
    std::vector<Correction> corrections;
    listedWords(entries, &corrections);
    return applyCorrections(text, corrections);
}
namespace { constexpr size_t kNameListBytes = 600; }
bool nameListFits(const std::vector<std::string> &words) { return joinWords(words).size() + words.size() <= kNameListBytes; }
std::string nameList(const std::vector<std::string> &words, const std::vector<std::string> &first) {
    auto order = first;
    for (const auto &w : words) if (std::find(first.begin(), first.end(), w) == first.end()) order.push_back(w);
    std::string s;
    for (const auto &w : order) {
        if (s.size() + w.size() + 2 > kNameListBytes) break;
        s += (s.empty() ? "" : ", ") + w;
    }
    return "Names used in this text: " + s + ".";
}

WordCorrector::WordCorrector(Lm &lm, std::vector<std::string> listed) : m_lm(lm), m_listed(std::move(listed)) {
    for (const auto &w : m_listed) {
        m_spellings[lower(w)].push_back(w);
        m_longest = std::max(m_longest, splitWords(w).size());
    }
}
const Phones &WordCorrector::sound(const std::string &text) {
    const auto it = m_sounds.find(text);
    if (it != m_sounds.end()) return it->second;
    if (m_sounds.size() > 20000) m_sounds.clear();
    return m_sounds[text] = phones(text);
}
bool WordCorrector::listedAt(const std::vector<std::string> &words, size_t i, Candidate &found) const {
    for (size_t n = std::min(m_longest, words.size() - i); n > 0; --n) {
        const auto heard = joinWords(words, i, i + n);
        for (const auto &text : {heard, withoutPossessive(heard)}) {
            const auto it = m_spellings.find(lower(text));
            if (it == m_spellings.end()) continue;
            // Of two entries that differ in capitals, the one heard stays.
            const auto same = std::find(it->second.begin(), it->second.end(), text);
            const auto &w = same != it->second.end() ? *same : it->second.front();
            found = {0, int(n), heard, w + heard.substr(text.size()), w};
            return true;
        }
    }
    return false;
}
bool WordCorrector::candidate(const std::vector<std::string> &words, size_t i, Candidate &best) {
    if (listedAt(words, i, best)) return true;
    best.distance = 2;
    std::string heard;
    for (size_t n = 1; n <= 3 && i + n <= words.size(); ++n) {
        heard += (n > 1 ? " " : "") + words[i + n - 1];
        Candidate inside;  // a span that reaches into a listed word is not replaced
        if (n > 1 && listedAt(words, i + n - 1, inside)) break;
        const auto bare = withoutPossessive(heard);
        for (const auto &w : m_listed) {
            if (n > splitWords(w).size() + 2) continue;
            const double d = soundDistance(Phones(sound(bare)), sound(w));
            if (d <= maxDistance && d < best.distance) best = {d, int(n), heard, w + heard.substr(bare.size()), w};
        }
    }
    return best.distance <= 1;
}
std::pair<double, double> WordCorrector::scores(const std::string &preamble, const std::string &before,
        const std::string &heard, const std::string &written, const std::string &right) {
    const std::string space = before.empty() ? "" : " ", after = right.empty() || right.size() > 256 ? "" : " " + right;
    m_lm.setPreamble(1, preamble);
    m_lm.context(1, before);
    const auto lps = m_lm.continuations(1, {space + heard + after, space + written + after});
    return {lps[0], lps[1]};
}
namespace {
// The last kLeft words before `end`.
std::string leftContext(const std::vector<std::string> &words, size_t end) {
    std::vector<std::string> recent(words.begin() + long(end - std::min(end, size_t(kLeft))), words.begin() + long(end));
    for (auto &w : recent) if (w.size() > 64) w = "…";  // an endless "word" would fill the model's memory
    return joinWords(recent);
}
// Words that sound the same or nearly so, the pairs speech recognisers confuse.
// Written for Sayline and checked against Flite's pronunciations. No negations, and no
// pairs where a wrong choice reads well but says something else (is/was, he/we).
const char *const kSoundAlikes[] = {
    "to too two", "there their they're", "your you're", "its it's", "then than", "our hour are", "hear here",
    "new knew", "by buy bye", "for four fore", "one won", "ate eight", "see sea", "be bee", "right write rite",
    "where wear ware were we're", "weather whether", "which witch", "would wood", "through threw",
    "passed past", "peace piece", "plain plane", "principal principle", "rain reign rein", "sail sale",
    "scene seen", "son sun", "some sum", "stair stare", "steal steel", "tail tale", "waist waste",
    "wait weight", "way weigh", "weak week", "whole hole", "accept except", "affect effect", "allowed aloud",
    "altar alter", "bare bear", "base bass", "beat beet", "been bean bin", "berry bury", "blew blue",
    "board bored", "brake break", "cell sell", "cent sent scent", "cite site sight", "coarse course",
    "council counsel", "dear deer", "die dye", "fair fare", "feat feet", "flour flower", "forth fourth",
    "grate great", "groan grown", "guessed guest", "hair hare", "heal heel", "heard herd", "higher hire",
    "him hymn", "knight night", "lead led", "loan lone", "made maid", "mail male", "main mane", "meat meet",
    "missed mist", "morning mourning", "or oar ore", "pail pale", "pain pane", "pair pear",
    "patience patients", "pause paws", "peak peek", "peer pier", "pray prey", "presence presents", "rap wrap",
    "read red reed", "ring wring", "road rode rowed", "role roll", "root route", "rose rows", "sole soul",
    "stake steak", "stationary stationery", "suite sweet", "toe tow", "vain vein", "wail whale", "wave waive",
    "war wore", "warn worn", "in inn", "hall haul", "horse hoarse", "idle idol", "marshal martial",
    "medal meddle", "might mite", "miner minor", "muscle mussel", "pole poll", "pore pour", "profit prophet",
    "aunt ant", "air heir", "aisle isle i'll", "all awl", "ball bawl", "band banned", "billed build",
    "boarder border", "bough bow", "boy buoy", "bread bred", "bridal bridle", "capital capitol",
    "ceiling sealing", "cereal serial", "chews choose", "chord cord", "creak creek", "cue queue",
    "current currant", "dew due do", "earn urn", "fir fur", "flea flee", "flew flu", "foul fowl", "gait gate",
    "genes jeans", "key quay", "leak leek", "lessen lesson", "maize maze", "manner manor", "seam seem",
    "sew so sow", "shear sheer", "side sighed", "soar sore", "straight strait", "taught taut", "tea tee",
    "team teem", "tide tied", "throne thrown", "while wile", "whine wine", "yoke yolk", "you yew", "of off",
    "lose loose", "quiet quite", "and an", "in and", "this these", "his is", "as has",
    "of have", "lay lie", "rise raise", "desert dessert", "later latter", "advice advise", "breath breathe",
    "choose chose", "conscious conscience", "device devise", "thought though taught", "from form",
    "trail trial", "angel angle", "personal personnel", "access excess", "adapt adopt",
    "he's his", "on an", "we'll will well", "who's whose",
    "than that",};
}  // namespace

bool WordCorrector::soundAlike(const std::vector<std::string> &before, const std::vector<std::string> &words, size_t i,
                               std::string &written) {
    static const std::map<std::string, std::set<std::string>> alike = [] {
        std::map<std::string, std::set<std::string>> m;
        for (const char *line : kSoundAlikes)
            for (const auto &a : splitWords(line))
                for (const auto &b : splitWords(line)) if (a != b) m[a].insert(b);
        return m;
    }();
    const auto it = alike.find(words[i]);
    const auto left = leftContext(before, before.size()), right = joinWords(words, i + 1, i + 1 + size_t(kRight));
    const auto key = left + "\n" + words[i] + "\n\n" + right;
    auto known = m_alike.find(key);
    if (known == m_alike.end()) {
        Choice best{i, "sound", words[i], "", left, right};
        double top = -1e300;
        for (const auto &other : it->second) {
            auto heard = words[i], instead = other;
            // The first word: the model expects a capital, and without one its choice is poor.
            if (left.empty()) { capitalize(heard); capitalize(instead); }
            const auto s = scores("", left, heard, instead, right);
            const double need = sound(words[i]) == sound(other) ? soundMargin : nearSoundMargin;
            if (s.second - s.first - need > top) {
                top = s.second - s.first - need;
                best.written = other; best.heardScore = s.first; best.writtenScore = s.second; best.margin = need;
            }
        }
        best.scored = true;
        best.accepted = top > 0;
        best.provisional = i + 1 + size_t(kRight) > words.size();
        if (trace && (best.accepted || traceKept)) trace(best);
        known = m_alike.emplace(key, best.accepted ? best.written : "").first;
    }
    written = known->second;
    return !written.empty();
}
bool WordCorrector::mayBeAlike(const std::string &word) const {
    static const std::set<std::string> all = [] {
        std::set<std::string> m;
        for (const char *line : kSoundAlikes) for (const auto &w : splitWords(line)) m.insert(w);
        // Spoken list numbers: whether "two" opens an item is decided later, as a list.
        for (const char *w : {"one", "two", "four", "eight"}) m.erase(w);
        return m;
    }();
    return all.count(word) && !m_spellings.count(word) && !m_keep.count(word);
}
WordCorrector::Result WordCorrector::apply(const std::vector<std::string> &words, int stable, bool flush) {
    Result r{{}, -1};
    for (size_t i = 0; i < words.size();) {
        if (int(i) >= stable && r.stable < 0) r.stable = int(r.words.size());
        Candidate c, later;
        bool have = r.stable < 0 && candidate(words, i, c);
        // "the Danosh": the better match starts one or two words later
        if (have)
            for (size_t j = i + 1; j < i + size_t(c.length); ++j)
                if (candidate(words, j, later) && later.distance < c.distance) have = false;
        if (!have || c.heard == c.listed) {
            const size_t n = have ? size_t(c.length) : 1;
            if (!have && r.stable < 0 && mayBeAlike(words[i])) {
                if (int(i) + 1 + kRight > stable && !flush) { r.stable = int(r.words.size()); continue; }  // wait for more words
                std::string written;
                if (soundAlike(r.words, words, i, written)) { r.words.push_back(written); ++i; continue; }
            }
            for (size_t k = 0; k < n; ++k) r.words.push_back(words[i + k]);
            i += n;
            continue;
        }
        const size_t end = i + size_t(c.length);
        // "say line", "pipe wire": the name's own letters. Short ones are often two words ("in to").
        const auto letters = lower(c.listed), said = lower(c.heard);
        const auto closed = [](std::string s) { s.erase(std::remove(s.begin(), s.end(), ' '), s.end()); return s; };
        if (c.length > 1 && closed(said).size() >= 6 && closed(said) == closed(letters) && said != letters) {
            if (trace && m_reported.insert(std::to_string(i) + "\n" + c.heard).second)
                trace({i, "joined", c.heard, c.listed, leftContext(r.words, r.words.size()),
                       joinWords(words, end, end + size_t(kRight)), 0, 0, 0, false, true});
            for (const auto &w : splitWords(c.listed)) r.words.push_back(w);
            i = end;
            continue;
        }
        const auto key = lower(joinWords(r.words, r.words.size() > 8 ? r.words.size() - 8 : 0)) + "\n" + lower(c.heard) + "\n" + c.listed;
        auto it = m_decided.find(key);
        bool use = false;
        if (it == m_decided.end()) {
            if (int(end) + kRight > stable && !flush) { r.stable = int(r.words.size()); continue; }  // wait for more words
            // Only the capitals differ: keep lower case only if clearly right (Mark / mark).
            const double need = lower(c.heard) == lower(c.listed) ? -caseMargin : c.distance <= nearDistance ? margin : farMargin;
            // Only this name: with others next to it, right and wrong swaps score closer together.
            const auto before = leftContext(r.words, r.words.size()), right = joinWords(words, end, end + size_t(kRight));
            const auto s = scores(nameList({c.name}) + "\n\n", before, c.heard, c.listed, right);
            const bool accept = s.second - s.first > need;
            if (trace) trace({i, "listed", c.heard, c.listed, before, right, s.first, s.second, need, true, accept,
                              end + size_t(kRight) > words.size()});
            // Decided in a pause with too few words after it: ask again when there are more.
            if (end + size_t(kRight) <= words.size()) it = m_decided.emplace(key, accept).first;
            else use = accept;
        }
        if (it != m_decided.end()) use = it->second;
        if (use) for (const auto &w : splitWords(c.listed)) r.words.push_back(w);
        else for (size_t k = i; k < end; ++k) r.words.push_back(words[k]);
        i = end;
    }
    if (r.stable < 0) r.stable = int(r.words.size());
    return r;
}
}  // namespace sayline
