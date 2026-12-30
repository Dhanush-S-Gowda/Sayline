#include "live_formatter.h"
#include <algorithm>
#include <cctype>

namespace sayline {
namespace {
constexpr size_t kWindowMax = 2000, kWindowKeep = 800;  // characters of context
constexpr size_t kLongWord = 64;                         // bytes; such a "word" is not language
constexpr size_t kPass = 24;                             // pending words scored at once
bool upper(char c) { return c >= 'A' && c <= 'Z'; }
std::string lower(std::string s) { for (char &c : s) if (upper(c)) c += 32; return s; }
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
// Where the last `bytes` of a text start, moved forward to a whole character.
size_t tail(const std::string &s, size_t bytes) {
    size_t at = s.size() > bytes ? s.size() - bytes : 0;
    while (at < s.size() && (s[at] & 0xC0) == 0x80) ++at;
    return at;
}
// The text ends with "1." at the start of a line. Words carry no full stop of
// their own, so only a list marker looks like that.
bool endsWithMarker(const std::string &s) {
    if (s.size() < 2 || s.back() != '.') return false;
    size_t i = s.size() - 1;
    while (i && s[i - 1] >= '0' && s[i - 1] <= '9') --i;
    return i + 1 < s.size() && (!i || s[i - 1] == '\n');
}
// A word written after `s` begins the text, a line or a sentence.
bool startsSentence(std::string s) {
    static const std::vector<std::string> openers{"\"", "'", "“", "‘", "(", "[", "{", "«", "¿", "¡"};
    static const std::vector<std::string> closers{"\"", "'", "”", "’", ")", "]", "}", "»"};
    s = strip(s, openers, false);
    const size_t end = s.find_last_not_of(" \t");
    if (end == std::string::npos || s[end] == '\n') return true;
    if (end + 1 == s.size()) return false;  // joined to what is before: "example.com"
    s = strip(s.substr(0, end + 1), closers, false);
    return !s.empty() && (s.back() == '.' || s.back() == '?' || s.back() == '!');
}
// Words that only have a capital because they start a sentence; names are not among them.
bool opener(const std::string &w) {
    static const std::vector<std::string> words{"a", "also", "and", "as", "at", "because", "but", "for", "he", "however",
        "if", "in", "it", "now", "on", "or", "she", "so", "that", "the", "then", "there", "therefore", "these", "they",
        "this", "those", "thus", "we", "what", "when", "which", "you"};
    return std::find(words.begin(), words.end(), w) != words.end();
}
// The last line of the text is a list item.
bool inListItem(const std::string &s) {
    const size_t line = s.find_last_of('\n') + 1;  // 0 without one
    size_t i = line;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
    return i > line && i < s.size() && s[i] == '.';
}
// Words that open a sentence which no longer belongs to a list item. 2: they
// do so even where no sentence has ended.
int closesList(const std::vector<std::string> &words, size_t i) {
    static const std::vector<std::string> phrases{"these are", "those are", "now", "there are a couple", "overall", "therefore this",
                                                  "in the next paragraph", "in summary", "in conclusion"};
    const auto next = lower(joinWords(words, i, i + 4)) + " ";
    const auto opens = [&](const std::string &p) { return next.rfind(p + " ", 0) == 0; };
    if (opens("so finally")) return 2;
    return std::any_of(phrases.begin(), phrases.end(), opens) ? 1 : 0;
}
bool loneI(const std::string &w) {  // i, i'm, i'll ... as heard
    return w == "i" || w.rfind("i'", 0) == 0 || w.rfind("i’", 0) == 0;
}
}  // namespace

std::vector<std::string> transcriptWords(const std::string &text) {
    static const std::vector<std::string> lead{"\"", "'", "“", "‘", "(", "[", "{", "«", "¿", "¡"};
    static const std::vector<std::string> closers{"\"", "'", "”", "’", ")", "]", "}", "»"};
    static const std::vector<std::string> trail{".", ",", "!", "?", ";", ":", "\"", "'", "”", "’", ")", "]", "}", "»", "…"};
    std::vector<std::string> out;
    bool start = true;
    for (const auto &raw : splitWords(text)) {
        auto w = strip(strip(raw, lead, true), trail, false);
        const auto bare = strip(raw, closers, false);
        const bool ends = !bare.empty() && (bare.back() == '.' || bare.back() == '?' || bare.back() == '!'
            || (bare.size() >= 3 && bare.compare(bare.size() - 3, 3, "…") == 0));
        const bool empty = w.empty();
        if (!empty) {
            if (start && upper(w[0]) && !isPronounI(w) && !(w.size() > 1 && upper(w[1]))) w[0] += 32;
            out.push_back(std::move(w));
        }
        start = ends || (start && empty);
    }
    return out;
}

LiveFormatter::LiveFormatter(const std::string &gguf, std::vector<std::string> listed, int threads)
    : m_lm(std::make_unique<Lm>(gguf, threads)), m_search(std::make_unique<GapSearch>(*m_lm)) {
    for (int id : m_search->gapTokens())
        if (m_lm->piece(id).find_first_not_of(' ') != std::string::npos) m_punctuation.push_back(id);
    // The caller's list need not come from parseWordList.
    listed = listedWords(limitWords(listed), &m_corrections);
    if (!listed.empty()) {
        // Without the list, unusual names surprise the small model so much that
        // it puts line breaks in front of them.
        m_lm->setPreamble(0, nameList(listed) + "\n\n");
        for (const auto &w : listed) for (const auto &part : splitWords(w)) m_search->keepCase.insert(part);
        m_listed = listed;
        m_corrector = std::make_unique<WordCorrector>(*m_lm, std::move(listed));
    }
}
void LiveFormatter::reset() {
    m_text.clear(); m_done.clear(); m_marks.clear(); m_words.clear();
    m_stable = 0; m_flush = false; m_windowStart = 0;
    if (m_corrector) m_corrector->reset();
    if (!m_used.empty()) { m_used.clear(); m_lm->setPreamble(0, nameList(m_listed) + "\n\n"); }
}
// With a list too long to show, the model gets the names that this text uses.
void LiveFormatter::hintNames() {
    if (nameListFits(m_listed)) return;
    const auto text = " " + joinWords(m_words) + " ";
    const size_t before = m_used.size();
    for (const auto &w : m_listed) {
        const auto at = text.find(" " + w);
        if (at == std::string::npos || (text[at + 1 + w.size()] != ' ' && text[at + 1 + w.size()] != '\'')) continue;
        if (std::find(m_used.begin(), m_used.end(), w) == m_used.end()) m_used.push_back(w);
    }
    if (m_used.size() != before) m_lm->setPreamble(0, nameList(m_listed, m_used) + "\n\n");
}
void LiveFormatter::setTranscript(const std::string &text, bool flush) {
    m_words = transcriptWords(text);
    if (!m_corrections.empty()) m_words = splitWords(applyCorrections(joinWords(m_words), m_corrections));
    m_flush = flush;
    m_stable = flush ? int(m_words.size()) : std::max(0, int(m_words.size()) - 1);  // the newest word may still change
    if (m_corrector) {
        auto r = m_corrector->apply(m_words, m_stable, flush);
        m_words = std::move(r.words); m_stable = r.stable;
        hintNames();
    }
    // The pronoun is never in doubt: the model reads it the way it is written.
    for (size_t i = 0; i < m_words.size(); ++i)
        if (loneI(m_words[i]) && !listedStartsAt(i)) capitalize(m_words[i]);
    rollBack();
}
void LiveFormatter::rollBack() {
    size_t k = 0;
    while (k < std::min(m_done.size(), m_words.size()) && lower(m_done[k]) == lower(m_words[k])) ++k;
    if (k == m_done.size()) return;
    m_done.resize(k); m_marks.resize(k);
    m_text.resize(k ? m_marks.back() : 0);
    if (m_windowStart >= m_text.size()) m_windowStart = tail(m_text, kWindowKeep);
}
std::string LiveFormatter::window() {
    if (m_text.size() - m_windowStart > kWindowMax) {
        // Move to a sentence start, or failing that a word start.
        size_t from = m_text.size() - kWindowKeep, at = m_text.find(". ", from);
        at = at == std::string::npos || at + 200 > m_text.size() ? m_text.find(' ', from) : at + 1;
        if (at != std::string::npos) m_windowStart = at + 1;
    }
    return m_text.substr(m_windowStart);
}
std::string LiveFormatter::pending() const {
    return joinWords(m_words, std::min(m_done.size(), m_words.size()));
}
bool LiveFormatter::listedStartsAt(size_t i) const {
    const auto rest = joinWords(m_words, i, i + kMaxListedBytes) + " ";
    return std::any_of(m_listed.begin(), m_listed.end(), [&](const std::string &w) {
        if (rest.compare(0, w.size(), w) != 0) return false;
        const auto head = rest.substr(0, rest.find(' ', w.size()));  // whole words only
        return head == w || withoutPossessive(head) == w;
    });
}
void LiveFormatter::commit(const std::string &gap, const std::string &word, const std::string &heard) {
    auto space = gap, shown = word;
    // "1. Text", however the number and the item arrived: one space.
    if (endsWithMarker(m_text)) {
        space = " ";
        for (const char *open : {"\"", "“", "‘", "(", "[", "{", "«"})
            if (gap.find(open) != std::string::npos) space += open;
    }
    // Capitals beyond doubt do not depend on the model. Every word is written
    // here, so this holds on every path; only a listed word says otherwise.
    if (startsSentence(m_text + space) && !listedStartsAt(m_done.size())) capitalize(shown);
    m_text += space + shown;
    m_done.push_back(heard.empty() ? shown : heard);
    m_marks.push_back(m_text.size());
}
bool LiveFormatter::step() {
    size_t i = m_done.size();
    const size_t first = i, stable = size_t(m_stable);
    if (stable <= i) return false;
    // The model skips an endless "word" and sees only its last letters afterwards.
    if (m_words[i].size() > kLongWord) {
        commit(m_text.empty() ? "" : " ", m_words[i]);
        m_windowStart = tail(m_text, kLongWord / 4);
        return true;
    }
    size_t limit = i;  // the words before the next one of those
    while (limit < m_words.size() && m_words[limit].size() <= kLongWord) ++limit;

    if (!m_text.empty()) {  // 1. one pass over the raw words accepts every plain boundary it can
        const std::vector<std::string> pending(m_words.begin() + long(i), m_words.begin() + long(std::min({stable, i + kPass, limit})));
        const auto base = window();
        const auto &c = m_lm->context(0, base + " " + joinWords(pending));
        const size_t preamble = c.text.size() - base.size() - 1 - joinWords(pending).size();
        std::vector<std::pair<size_t, size_t>> starts;  // byte offset, token index (start token = 0)
        size_t offset = 0;
        for (size_t n = 1; n < c.ids.size(); ++n) { starts.push_back({offset, n}); offset += m_lm->piece(c.ids[n]).size(); }
        size_t pos = preamble + base.size();
        bool uncertain = false;
        for (const auto &w : pending) {
            const auto it = std::lower_bound(starts.begin(), starts.end(), std::pair<size_t, size_t>{pos, 0});
            const Dist *dist = it != starts.end() && it->first == pos ? c.distAfter(int(it->second)) : nullptr;
            if (!dist || (inListItem(m_text) && closesList(m_words, m_done.size()) == 2)) { uncertain = true; break; }
            float mark = -1e30f;
            for (int id : m_punctuation) mark = std::max(mark, (*dist)[size_t(id)]);
            if ((*dist)[size_t(c.ids[it->second])] - mark < tau) { uncertain = true; break; }
            commit(" ", w);
            pos += 1 + w.size();
        }
        if (!uncertain) return true;
        i = m_done.size();
        if (i == limit) return true;
    }

    // 2. the full search at this boundary, once there is enough right context
    if (i + size_t(lookahead) > stable && limit == m_words.size() && !m_flush) return m_done.size() > first;
    const std::vector<std::string> right(m_words.begin() + long(i), m_words.begin() + long(std::min(i + size_t(lookahead), limit)));
    auto o = options;
    if (const int k = listNumberWords(right)) {
        // Item 2 needs an item 1; item 1 needs punctuation before it.
        const int number = listNumber(right[size_t(k) - 1]);
        o.numbers = number == 1 ? SearchOptions::AfterPunctuation
            : ("\n" + m_text).find("\n" + std::to_string(number - 1) + ".") != std::string::npos ? SearchOptions::Anywhere
            : SearchOptions::Never;
    }
    const auto found = m_search->search(0, window(), joinWords(right), o);
    auto r = found[0];
    auto shown = splitWords(r.words);
    // A capital inside a sentence ("on the Now there are"): end the sentence
    // there if the model nearly agrees, else keep the word as it was.
    const auto ends = [](const std::string &gap) { return gap.find_first_of(".!?") != std::string::npos; };
    if (upper(shown[0][0]) && opener(right[0]) && !startsSentence(m_text + r.gap)
        && r.gap.find_first_of(":\"") == std::string::npos) {
        const auto other = std::find_if(found.begin(), found.end(), [&](const GapResult &g) {
            return ends(g.gap) && g.logprob > r.logprob - 1.0;
        });
        if (other != found.end()) { r = *other; shown = splitWords(r.words); }
        else shown[0] = right[0];
    }
    auto gap = r.gap;
    if (m_text.empty()) gap.erase(0, std::min(gap.find_first_not_of(" \n\t"), gap.size()));
    const int k = lower(shown[0]) != lower(right[0]) ? listNumberWords(right) : 0;
    if (k) {  // "one everyone" → "1. Everyone", "and three the" → "3. The"
        if (!m_text.empty() && std::stoi(shown[0]) > 1)  // one line break between items, no blank line
            for (size_t at; (at = gap.find("\n\n")) != std::string::npos;) gap.erase(at, 1);
        // An "and" that became part of the number adds nothing itself.
        if (k == 2) { m_text += gap; m_done.push_back(right[0]); m_marks.push_back(m_text.size()); gap.clear(); }
        commit(gap, shown[0], right[size_t(k) - 1]);
        // The item's own word, not the search's: that one capitalised listed words too.
        if (right.size() > size_t(k)) commit(" ", right[size_t(k)]);
    // transcriptWords has lowered the recogniser's sentence starts, so a capital
    // that is left was meant ("K", "Python"): the search only chose the gap.
    } else {
        // A blank line before the sentence that leaves a list.
        const int closing = inListItem(m_text) ? closesList(m_words, i) : 0;
        if (closing && (ends(gap) || closing == 2)) {
            if (!ends(gap)) gap = ". ";
            const size_t at = std::min(gap.find_first_of(" \n"), gap.size());
            const size_t to = std::min(gap.find_first_not_of(" \n", at), gap.size());
            gap.replace(at, to - at, "\n\n");
        }
        commit(gap, upper(right[0][0]) ? right[0] : shown[0], right[0]);
    }
    return true;
}
std::string LiveFormatter::finish() {
    if (m_text.empty()) return m_text;
    auto gap = m_search->search(0, window(), m_lm->endText(), options)[0].gap;
    while (!gap.empty() && std::isspace((unsigned char)gap.back())) gap.pop_back();
    return m_text + gap;
}
}  // namespace sayline
