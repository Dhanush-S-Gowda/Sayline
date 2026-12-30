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
bool endsSentence(const std::string &s) {
    const size_t end = s.find_last_not_of(" \t\n");
    return end != std::string::npos && (s[end] == '.' || s[end] == '?' || s[end] == '!');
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
// "one of", "one or two", "at two": a number, not a list item.
bool ordinaryNumber(const std::vector<std::string> &words, size_t i) {
    static const std::vector<std::string> before{"the", "a", "no", "which", "that", "this", "each", "every", "any", "only",
        "just", "at", "another", "some", "or", "than", "about", "those", "these", "other", "chapter", "page", "number"};
    static const std::vector<std::string> after{"of", "or", "more", "another", "day", "time", "by", "hour", "hours", "minute",
        "minutes", "days", "weeks", "months", "years", "people", "o'clock", "and"};
    const auto in = [](const std::vector<std::string> &l, const std::string &w) { return std::find(l.begin(), l.end(), w) != l.end(); };
    return (i && in(before, lower(words[i - 1]))) || (i + 1 < words.size() && in(after, lower(words[i + 1])));
}
constexpr size_t kListReach = 16;  // how far a "two" may follow its "one"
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
    }
    m_corrector = std::make_unique<WordCorrector>(*m_lm, std::move(listed));
    for (const auto &c : m_corrections) for (const auto &w : splitWords(c.written)) m_corrector->keep(lower(w));
}
void LiveFormatter::setTrace(Trace trace, bool kept) {
    m_trace = std::move(trace);
    m_corrector->trace = m_trace;
    m_corrector->traceKept = kept;
}
void LiveFormatter::reset() {
    m_traced.clear();
    m_text.clear(); m_done.clear(); m_marks.clear(); m_words.clear();
    m_stable = 0; m_flush = false; m_windowStart = 0;
    m_ready = m_firm = m_shortSize = m_partner = m_opened = 0;
    m_corrector->reset();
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
    if (m_trace)
        for (const auto &c : m_corrections)
            for (size_t i = 0; i + c.heard.size() <= m_words.size(); ++i) {
                const auto heard = joinWords(m_words, i, i + c.heard.size()), written = applyCorrections(heard, {c});
                if (written != heard && m_traced.insert({i, c.written}).second)
                    m_trace({i, "correction", heard, written, "", "", 0, 0, 0, false, true});
            }
    if (!m_corrections.empty()) m_words = splitWords(applyCorrections(joinWords(m_words), m_corrections));
    m_flush = flush;
    m_stable = flush ? int(m_words.size()) : std::max(0, int(m_words.size()) - 1);  // the newest word may still change
    m_ready = size_t(m_stable);
    auto r = m_corrector->apply(m_words, m_stable, flush);
    m_words = std::move(r.words); m_stable = r.stable;
    hintNames();
    // The pronoun is never in doubt: the model reads it the way it is written.
    for (size_t i = 0; i < m_words.size(); ++i)
        if (loneI(m_words[i]) && !listedStartsAt(i)) capitalize(m_words[i]);
    rollBack();
    // Decided in a pause with too few words after it: decide again now that there are more.
    if (m_done.size() > m_firm && m_words.size() > m_shortSize) truncate(m_firm);
}
void LiveFormatter::rollBack() {
    size_t k = 0;
    while (k < std::min(m_done.size(), m_words.size()) && lower(m_done[k]) == lower(m_words[k])) ++k;
    if (k < m_done.size()) truncate(k);
}
void LiveFormatter::truncate(size_t k) {
    m_firm = std::min(m_firm, k);
    if (m_opened >= k) m_partner = 0;
    m_done.resize(k); m_marks.resize(k);
    m_text.resize(k ? m_marks.back() : 0);
    if (m_windowStart >= m_text.size()) m_windowStart = tail(m_text, kWindowKeep);
}
void LiveFormatter::settle(size_t boundary) {
    if (boundary + size_t(lookahead) < m_words.size()) m_firm = m_done.size();
    else m_shortSize = m_words.size();
}
// Inside an item: does the word at `i` start a new paragraph? The model says how
// much better a sentence end fits than none (`end`), and a blank line than a
// plain sentence end; the first word helps.
bool LiveFormatter::leavesList(size_t i) {
    static const std::set<std::string> opening{"after", "all", "any", "apart", "come", "despite", "do", "everything", "i",
        "if", "let", "now", "okay", "otherwise", "overall", "personally", "please", "serve", "so", "still", "thank",
        "thanks", "that", "then", "we", "which"};
    static const std::set<std::string> continuing{"he", "it", "its", "keep", "nobody", "nothing", "readers", "she",
        "they"};
    const auto right = joinWords(m_words, i, i + size_t(listContext)), first = lower(m_words[i]);
    auto capital = right;
    capitalize(capital);
    m_lm->context(0, window());
    const auto lp = m_lm->continuations(0, {".\n\n" + capital, ". " + capital, " " + right});
    const double end = lp[1] - lp[2];
    return end > 2.0 && lp[0] - lp[1] + 0.25 * std::min(end, 6.0) + 3.0 * double(opening.count(first))
        - double(continuing.count(first)) > listLeave;
}
long LiveFormatter::listPartner(size_t i) const {
    for (size_t j = i + 2; j <= i + kListReach; ++j) {
        // Its item and the words after it decide, so wait for them.
        if (j + size_t(lookahead) > m_ready && !m_flush) return -1;
        if (j >= m_words.size()) return 0;
        if (listNumber(m_words[j]) == 1 && !ordinaryNumber(m_words, j)) return 0;  // that one opens it
        if (listNumber(m_words[j]) == 2 && !ordinaryNumber(m_words, j)) return long(j);
    }
    return 0;
}
bool LiveFormatter::startsList(size_t i, size_t j) {
    auto first = joinWords(m_words, i + 1, j), second = joinWords(m_words, j + 1, j + size_t(lookahead));
    const auto one = m_words[i], two = m_words[j];
    auto One = one, Two = two, First = first, Second = second;
    for (auto *w : {&One, &Two, &First, &Second}) capitalize(*w);
    m_lm->context(0, window());
    const std::string lead = m_text.empty() ? "" : ":\n";
    const auto lp = m_lm->continuations(0, {
        lead + "1. " + First + ".\n2. " + Second,
        " " + one + " " + first + " " + two + " " + second,
        ". " + One + " " + first + ". " + Two + " " + second,
        ", " + one + " " + first + ", " + two + " " + second});
    return lp[0] - std::max({lp[1], lp[2], lp[3]}) > listStart;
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
    // No decision before `lookahead` following words exist, except in a pause.
    const size_t full = m_flush ? m_words.size() : m_ready + 1 - std::min(m_ready + 1, size_t(lookahead));
    // The model skips an endless "word" and sees only its last letters afterwards.
    if (m_words[i].size() > kLongWord) {
        commit(m_text.empty() ? "" : " ", m_words[i]);
        settle(i);
        m_windowStart = tail(m_text, kLongWord / 4);
        return true;
    }
    size_t limit = i;  // the words before the next one of those
    while (limit < m_words.size() && m_words[limit].size() <= kLongWord) ++limit;

    // 1. one pass over the raw words accepts every plain boundary it can
    if (!m_text.empty() && !inListItem(m_text) && i < std::min({stable, full, limit})) {
        const std::vector<std::string> pending(m_words.begin() + long(i), m_words.begin() + long(std::min({stable, full, i + kPass, limit})));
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
            if (!dist || listNumberWords({w})) { uncertain = true; break; }
            float mark = -1e30f;
            for (int id : m_punctuation) mark = std::max(mark, (*dist)[size_t(id)]);
            if ((*dist)[size_t(c.ids[it->second])] - mark < tau) { uncertain = true; break; }
            commit(" ", w);
            settle(m_done.size() - 1);
            pos += 1 + w.size();
        }
        if (!uncertain) return true;
        i = m_done.size();
        if (i == limit || i >= stable) return true;
    }

    // 2. the full search at this boundary, once there is enough right context
    const bool inList = inListItem(m_text);
    const size_t need = size_t(inList ? std::max(listContext, lookahead) : lookahead);
    if (i + need > m_ready && limit == m_words.size() && !m_flush) return m_done.size() > first;
    const std::vector<std::string> right(m_words.begin() + long(i), m_words.begin() + long(std::min(i + size_t(lookahead), limit)));
    auto o = options;
    if (const int k = listNumberWords(right)) {
        // Item 2 needs an item 1; item 1 needs punctuation before it.
        const int number = listNumber(right[size_t(k) - 1]);
        o.numbers = number == 1 ? SearchOptions::AfterPunctuation
            : inList && ("\n" + m_text).find("\n" + std::to_string(number - 1) + ".") != std::string::npos ? SearchOptions::Anywhere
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
    int k = lower(shown[0]) != lower(right[0]) ? listNumberWords(right) : 0;
    bool noTwoYet = false;
    // "one ... two ...": the search sees only a few words, so look for the "two".
    if (!k && !inList && i < m_words.size() && listNumber(m_words[i]) == 1 && !ordinaryNumber(m_words, i)) {
        const long j = listPartner(i);
        if (j < 0) return m_done.size() > first;
        noTwoYet = !j && m_flush && i + kListReach + size_t(lookahead) >= m_words.size();
        if (j && startsList(i, size_t(j))) {
            const size_t end = m_text.find_last_not_of(' ');
            gap = m_text.empty() ? "" : std::string(".:;,!?").find(m_text[end]) == std::string::npos ? ":\n" : "\n";
            shown[0] = "1.";
            k = 1;
            m_partner = size_t(j);
            m_opened = i;
        }
    }
    if (!k && m_partner && i == m_partner) {
        gap = "\n"; shown[0] = "2."; k = 1;
        if (!endsSentence(m_text)) gap = ".\n";
    }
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
        // A blank line before the sentence that leaves a list; inside an item no other break.
        if (inList) {
            const int closing = closesList(m_words, i);
            const bool leave = (closing && (ends(gap) || closing == 2)) || gap.find("\n\n") != std::string::npos || leavesList(i);
            if (!leave && gap.find('\n') != std::string::npos && !ends(gap)) gap = ". ";
            gap.erase(std::remove(gap.begin(), gap.end(), '\n'), gap.end());
            while (!gap.empty() && gap.back() == ' ') gap.pop_back();
            if (leave) gap = (ends(gap) ? gap : ".") + "\n\n";
            else gap += " ";
        }
        commit(gap, upper(right[0][0]) ? right[0] : shown[0], right[0]);
    }
    settle(i);
    // A "two" may still come after the pause.
    if (noTwoYet) { m_firm = std::min(m_firm, i); m_shortSize = m_words.size(); }
    return true;
}
std::string LiveFormatter::finish() {
    if (m_text.empty()) return m_text;
    auto gap = m_search->search(0, window(), m_lm->endText(), options)[0].gap;
    while (!gap.empty() && std::isspace((unsigned char)gap.back())) gap.pop_back();
    return m_text + gap;
}
}  // namespace sayline
