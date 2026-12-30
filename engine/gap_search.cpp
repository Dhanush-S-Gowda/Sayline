#include "gap_search.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>

namespace sayline {
namespace {
constexpr double kNever = -std::numeric_limits<double>::infinity();
bool upper(char c) { return c >= 'A' && c <= 'Z'; }
bool alpha(char c) { return upper(c) || (c >= 'a' && c <= 'z') || (c & 0x80); }
bool digit(char c) { return c >= '0' && c <= '9'; }
std::string lower(std::string s) { for (char &c : s) if (upper(c)) c += 32; return s; }
bool endsWith(const std::string &s, const std::string &e) {
    return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0;
}

// Latin-script punctuation and symbols, spaces, tabs and line breaks. No emoji.
bool isGapText(const std::string &s) {
    for (size_t i = 0; i < s.size();) {
        const unsigned char b = s[i];
        unsigned c; int n;
        if (b < 0x80) { c = b; n = 1; }
        else if (b >= 0xC2 && b < 0xE0) { c = b & 0x1F; n = 2; }
        else if (b >= 0xE0 && b < 0xF0) { c = b & 0x0F; n = 3; }
        else return false;
        if (i + n > s.size()) return false;
        for (int k = 1; k < n; ++k) {
            if ((s[i + k] & 0xC0) != 0x80) return false;
            c = c << 6 | (s[i + k] & 0x3F);
        }
        i += n;
        if (c == ' ' || c == '\n' || c == '\t') continue;
        if (c < 0x80) { if (!std::ispunct(int(c))) return false; continue; }
        if (c < 0xC0) {
            static const std::set<unsigned> other{0xA0, 0xA6, 0xA9, 0xAA, 0xAD, 0xAE, 0xB0, 0xB2, 0xB3, 0xB5, 0xB9, 0xBA, 0xBC, 0xBD, 0xBE};
            if (c < 0xA0 || other.count(c)) return false;
            continue;
        }
        if (!((c >= 0x2010 && c <= 0x2027) || (c >= 0x2030 && c <= 0x205E))) return false;
    }
    return !s.empty();
}
const std::map<std::string, int> &numberWords() {
    static const std::map<std::string, int> words = [] {
        std::map<std::string, int> m{{"firstly", 1}, {"secondly", 2}, {"thirdly", 3}, {"fourthly", 4}, {"fifthly", 5}};
        int n = 0;
        for (const char *w : {"one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten"}) m[w] = ++n;
        n = 0;
        for (const char *w : {"first", "second", "third", "fourth", "fifth", "sixth", "seventh", "eighth", "ninth", "tenth"}) m[w] = ++n;
        return m;
    }();
    return words;
}
int numberOf(const std::string &word) {
    auto w = lower(word);
    while (!w.empty() && (w.back() == ',' || w.back() == '.' || w.back() == ':')) w.pop_back();
    const auto it = numberWords().find(w);
    return it == numberWords().end() ? 0 : it->second;
}
std::vector<std::string> caseVariants(const std::string &words) {
    std::vector<std::string> out{words};
    if (words.empty() || !alpha(words[0]) || (words[0] & 0x80) || isPronounI(words)) return out;
    if (words.size() > 1 && upper(words[1])) return out;  // acronyms
    auto other = words;
    other[0] ^= 0x20;
    out.push_back(other);
    return out;
}
std::string asListNumber(const std::string &words) {
    const auto parts = splitWords(words);
    const int k = listNumberWords(parts);
    if (!k) return {};
    auto rest = joinWords(parts, size_t(k));
    capitalize(rest);
    return std::to_string(numberOf(parts[size_t(k) - 1])) + "." + (rest.empty() ? "" : " " + rest);
}
int count(const std::string &s, const std::string &what) {
    int n = 0;
    for (size_t p = s.find(what); p != std::string::npos; p = s.find(what, p + what.size())) ++n;
    return n;
}
std::vector<std::string> openersNeeded(const std::string &prefix, const std::string &words) {
    static const std::vector<std::pair<std::string, std::string>> pairs{
        {"\"", "\""}, {"”", "“"}, {"’", "‘"}, {")", "("}, {"]", "["}, {"»", "«"}};
    std::vector<std::string> need;
    for (const auto &[close, open] : pairs) {
        const int closed = count(words, close);
        if (!closed) continue;
        if (close == open ? (count(prefix, close) + closed) % 2
                          : closed > count(words, open) + std::max(0, count(prefix, open) - count(prefix, close)))
            need.push_back(open);
    }
    return need;
}
// Nothing but spaces and tabs after the last line break.
bool atLineStart(const std::string &s) {
    size_t i = s.size();
    while (i && (s[i - 1] == ' ' || s[i - 1] == '\t')) --i;
    return i && s[i - 1] == '\n';
}
// Nothing, or a mark that can introduce a list, before the line breaks.
bool afterPunctuation(const std::string &s) {
    const size_t end = s.find_last_not_of(" \t\n");
    return end == std::string::npos || std::string(".:;,!?").find(s[end]) != std::string::npos;
}
bool afterLineBreakDigits(const std::string &s) {
    size_t i = s.size();
    while (i && digit(s[i - 1])) --i;
    return i && s[i - 1] == '\n';
}
}  // namespace

bool isPronounI(const std::string &w) {
    return !w.empty() && w[0] == 'I' && (w.size() == 1 || !(alpha(w[1]) || digit(w[1]) || w[1] == '_') || w.compare(1, 3, "’") == 0);
}
void capitalize(std::string &w) {
    if (w.empty()) return;
    if (w[0] >= 'a' && w[0] <= 'z') { w[0] -= 32; return; }
    const unsigned char a = w[0], b = w.size() > 1 ? w[1] : 0;
    if (a < 0xC3 || a > 0xC5 || (b & 0xC0) != 0x80) return;  // U+00C0..U+017F
    unsigned c = (a & 0x1Fu) << 6 | (b & 0x3Fu);
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) c -= 0x20;  // not the division sign; ß has no capital here
    else if (c == 0xFF) c = 0x178;                       // ÿ
    else if (c == 0x131) c = 'I';                        // dotless i
    else if (c == 0x17F) c = 'S';                        // long s
    // Pairs next to each other: the capital is the even one, or the odd one.
    else if (((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) && c % 2) --c;
    else if (((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) && c % 2 == 0) --c;
    else return;
    if (c < 0x80) w.replace(0, 2, 1, char(c));
    else { w[0] = char(0xC0 | c >> 6); w[1] = char(0x80 | (c & 0x3F)); }
}
std::string withoutPossessive(const std::string &w) {
    if (endsWith(w, "'s")) return w.substr(0, w.size() - 2);
    if (endsWith(w, "’s")) return w.substr(0, w.size() - 4);
    return w;
}
std::vector<std::string> splitWords(const std::string &text) {
    std::vector<std::string> out;
    for (size_t i = 0; i < text.size();) {
        while (i < text.size() && std::isspace((unsigned char)text[i])) ++i;
        const size_t start = i;
        while (i < text.size() && !std::isspace((unsigned char)text[i])) ++i;
        if (i > start) out.push_back(text.substr(start, i - start));
    }
    return out;
}
std::string joinWords(const std::vector<std::string> &words, size_t from, size_t to) {
    std::string s;
    for (size_t i = from; i < std::min(to, words.size()); ++i) s += (i > from ? " " : "") + words[i];
    return s;
}
int listNumber(const std::string &word) { return numberOf(word); }
int listNumberWords(const std::vector<std::string> &w) {
    if (!w.empty() && numberOf(w[0])) return 1;
    return w.size() > 1 && lower(w[0]) == "and" && numberOf(w[1]) ? 2 : 0;
}

GapSearch::GapSearch(Lm &lm) : m_lm(lm) {
    m_pieces.resize(size_t(lm.vocabSize()));
    for (int i = 0; i < lm.vocabSize(); ++i) {
        if (lm.isSpecial(i)) continue;
        const auto s = m_pieces[size_t(i)] = lm.piece(i);
        if (!s.empty() && std::all_of(s.begin(), s.end(), digit)) m_digits.push_back(i);
        if (!isGapText(s)) continue;
        // Never indent: models like "\n  1.", dictation does not.
        if (s.find("\n ") != std::string::npos || s.find("\n\t") != std::string::npos) continue;
        // Nor brackets: nobody dictates them, and the model puts them round whole sentences.
        if (s.find_first_of("()[]{}") != std::string::npos) continue;
        m_vocab.push_back(i);
        m_leadSpace.push_back(s[0] == ' ' || s[0] == '\t');
    }
}

std::vector<GapResult> GapSearch::search(int slot, const std::string &rawPrefix, const std::string &words, const SearchOptions &o) {
    auto prefix = rawPrefix;
    while (!prefix.empty() && std::isspace((unsigned char)prefix.back())) prefix.pop_back();
    const Dist slotNext = m_lm.context(slot, prefix).next();
    const bool glued = !prefix.empty() && (alpha(prefix.back()) || digit(prefix.back()));

    struct Ending { std::string text; int first; };
    std::vector<Ending> endings;
    const bool fixed = keepCase.count(withoutPossessive(words.substr(0, words.find(' ')))) > 0;
    for (const auto &v : fixed ? std::vector<std::string>{words} : caseVariants(words))
        for (const char *space : {" ", ""}) endings.push_back({space + v, m_lm.encode(space + v)[0]});
    const auto numbered = o.numbers == SearchOptions::Never ? std::string() : asListNumber(words);
    if (!numbered.empty()) endings.push_back({numbered, m_lm.encode(numbered)[0]});

    struct Found { std::string gap, ending; double score; Tokens path; };
    std::vector<Found> found;
    double best = kNever;
    std::vector<Lm::Row> rows;
    std::vector<Tokens> gaps{{}};
    std::vector<double> gapLp{0};
    for (int depth = 0; depth <= o.depth; ++depth) {
        std::vector<std::string> texts;
        for (const auto &g : gaps) { std::string t; for (int id : g) t += m_pieces[size_t(id)]; texts.push_back(t); }
        for (size_t i = 0; i < gaps.size(); ++i) {
            const auto &next = rows.empty() ? slotNext : rows[i].next;
            const auto joined = prefix + texts[i];
            const bool lineStart = atLineStart(joined);
            for (const auto &e : endings) {
                const bool spaced = e.text[0] == ' ';
                if (texts[i].empty() && glued && !spaced) continue;      // two words would merge
                if (spaced && endsWith(joined, "\n")) continue;          // would be indented
                // A hyphen only after a short word ("to-do"): "real time-gave" is no compound.
                if (texts[i] == "-" && !spaced && prefix.size() - (prefix.find_last_of(" \n") + 1) > 3) continue;
                if (e.text == numbered && !lineStart) continue;          // "I have 1. Question"
                if (e.text == numbered && o.numbers == SearchOptions::AfterPunctuation && !afterPunctuation(joined)) continue;
                const double s = gapLp[i] + next[size_t(e.first)];
                auto it = std::find_if(found.begin(), found.end(), [&](const Found &f) { return f.gap == texts[i] && f.ending == e.text; });
                if (it == found.end()) found.push_back({texts[i], e.text, s, gaps[i]});
                else if (s > it->score) { it->score = s; it->path = gaps[i]; }
                best = std::max(best, s);
            }
        }
        if (depth == o.depth) break;

        struct Next { double lp; int parent, token; };
        std::vector<Next> candidates;
        for (size_t i = 0; i < gaps.size(); ++i) {
            const auto &next = rows.empty() ? slotNext : rows[i].next;
            const auto joined = prefix + texts[i];
            const bool newline = endsWith(joined, "\n");
            for (size_t k = 0; k < m_vocab.size(); ++k) {
                if (newline && m_leadSpace[k]) continue;
                const double lp = gapLp[i] + next[size_t(m_vocab[k])];
                // A longer gap can only lose probability: this one cannot come back.
                if (lp >= best - o.margin) candidates.push_back({lp, int(i), m_vocab[k]});
            }
            if (afterLineBreakDigits(joined))
                for (int d : m_digits) {
                    const double lp = gapLp[i] + next[size_t(d)];
                    if (lp >= best - o.margin) candidates.push_back({lp, int(i), d});
                }
        }
        if (candidates.empty()) break;
        const size_t n = std::min(candidates.size(), size_t(std::min(o.beam, Lm::kRows / 2)));
        std::partial_sort(candidates.begin(), candidates.begin() + long(n), candidates.end(), [](const Next &a, const Next &b) { return a.lp > b.lp; });
        candidates.resize(n);
        std::vector<int> parents; Tokens tokens;
        std::vector<Tokens> grown; std::vector<double> lps;
        for (const auto &c : candidates) {
            parents.push_back(c.parent); tokens.push_back(c.token); lps.push_back(c.lp);
            grown.push_back(gaps[size_t(c.parent)]); grown.back().push_back(c.token);
        }
        rows = m_lm.step(slot, std::move(rows), parents, tokens);
        gaps = std::move(grown); gapLp = std::move(lps);
    }
    m_lm.release(rows);

    // Exact rescoring, each string once.
    std::stable_sort(found.begin(), found.end(), [](const Found &a, const Found &b) { return a.score > b.score; });
    std::set<std::string> seen;
    std::vector<Found> pairs;
    for (const auto &f : found) {
        if (seen.insert(f.gap + f.ending).second) pairs.push_back(f);
        if (int(pairs.size()) == o.rescore) break;
    }
    // The search sees only the first token of the words, so a quote or bracket
    // closed further on needs its opener tried explicitly.
    for (const auto &opener : openersNeeded(prefix, words)) {
        int added = 0;
        const auto existing = pairs;
        for (const auto &p : existing) {
            const bool spaced = p.ending[0] == ' ';
            const auto gap = p.gap + (spaced ? " " : "") + opener, ending = spaced ? p.ending.substr(1) : p.ending;
            if (p.gap.find(opener) != std::string::npos || !seen.insert(gap + ending).second) continue;
            pairs.push_back({gap, ending, 0, {}});
            if (++added == 4) break;
        }
    }
    // One string can be split into tokens in two ways, the tokenizer's and the
    // search's own; both probabilities count.
    const auto &c = m_lm.context(slot, prefix);
    std::vector<Tokens> feeds; std::vector<size_t> owner;
    std::vector<std::vector<double>> options(pairs.size());
    for (size_t k = 0; k < pairs.size(); ++k) {
        Tokens full{m_lm.startId()}, canon;
        const auto body = m_lm.encode(c.text + pairs[k].gap + pairs[k].ending);
        full.insert(full.end(), body.begin(), body.end());
        if (full.size() > c.ids.size() && std::equal(c.ids.begin(), c.ids.end(), full.begin())) {
            canon.assign(full.begin() + long(c.ids.size()), full.end());
            feeds.push_back(canon); owner.push_back(k);
        } else options[k].push_back(m_lm.resplit(slot, full));
        if (!pairs[k].path.empty()) {
            auto alt = pairs[k].path;
            const auto tail = m_lm.encode(pairs[k].ending);
            alt.insert(alt.end(), tail.begin(), tail.end());
            if (alt != canon) { feeds.push_back(alt); owner.push_back(k); }
        }
    }
    const auto lps = m_lm.extend(slot, feeds);
    for (size_t i = 0; i < feeds.size(); ++i) {
        double sum = 0;
        for (double lp : lps[i]) sum += lp;
        options[owner[i]].push_back(sum);
    }
    std::vector<GapResult> results;
    for (size_t k = 0; k < pairs.size(); ++k) {
        const double top = *std::max_element(options[k].begin(), options[k].end());
        double sum = 0;
        for (double v : options[k]) sum += std::exp(v - top);
        const bool spaced = pairs[k].ending[0] == ' ';
        results.push_back({pairs[k].gap + (spaced ? " " : ""), spaced ? pairs[k].ending.substr(1) : pairs[k].ending,
                           top + std::log(sum)});
    }
    std::stable_sort(results.begin(), results.end(), [](const GapResult &a, const GapResult &b) { return a.logprob > b.logprob; });
    static const std::set<std::string> joining{"and", "but", "or", "so", "because", "which", "although", "though", "while", "like"};
    if (!joining.count(lower(words.substr(0, words.find(' '))))) {
        const auto ending = std::find_if(results.begin(), results.end(), [&](const GapResult &r) {
            return r.gap.find_first_of(".!?") != std::string::npos && r.logprob + o.sentenceBonus > results[0].logprob;
        });
        if (results[0].gap.find_first_of(".!?") == std::string::npos && ending != results.end()) std::rotate(results.begin(), ending, ending + 1);
    }
    return results;
}
}  // namespace sayline
