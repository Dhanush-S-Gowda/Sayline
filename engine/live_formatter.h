#pragma once
// Punctuates a live word stream and corrects the user's words, as they arrive.
//
//     LiveFormatter f(modelPath, words);
//     f.reset();
//     f.setTranscript(text, flush);   whenever the recogniser's text changes
//     while (f.step()) show(f.formatted(), f.pending());
//     f.finish();                     after the last word
//
// Not thread safe: use it from one thread. The reference is model/stream_format.py.
#include <memory>
#include <string>
#include <vector>
#include "gap_search.h"
#include "words.h"

namespace sayline {

// Recogniser text to words without punctuation. Capitals it put at the start
// of its own sentences are lowered; others are kept.
std::vector<std::string> transcriptWords(const std::string &text);

class LiveFormatter {
public:
    LiveFormatter(const std::string &gguf, std::vector<std::string> listed, int threads = 2);
    void reset();
    // Reports word decisions; `kept` adds the sound-alike words left as heard.
    void setTrace(Trace trace, bool kept);
    // `flush`: the speaker paused or stopped, so do not wait for more words.
    void setTranscript(const std::string &text, bool flush);
    bool step();  // one unit of work; false when there is nothing to do for now
    std::string finish();
    const std::string &formatted() const { return m_text; }
    std::string pending() const;  // words not formatted yet
    size_t work() const { return m_lm->tokensRun(); }  // model tokens evaluated so far
    SearchOptions options;
    double tau = 0.5;      // accept a plain word when it beats punctuation by this many nats
    int lookahead = 4;     // words of right context for every decision
    // Lists, tuned on tests/engine/eval/lists_tune.txt. Leaving one needs a score
    // above listLeave; starting one, a list that reads at most -listStart nats
    // worse than prose.
    double listLeave = 0.75, listStart = -6.0;
    int listContext = 8;   // words after a boundary inside a list item
private:
    void commit(const std::string &gap, const std::string &word, const std::string &heard = {});
    void rollBack();
    void truncate(size_t words);
    void settle(size_t boundary);  // with full context behind it, what is written stays
    bool leavesList(size_t i);
    // The position of a "two" that makes the "one" at `i` a list; 0: none,
    // -1: more words are needed.
    long listPartner(size_t i) const;
    bool startsList(size_t i, size_t j);
    bool listedStartsAt(size_t i) const;  // a listed word begins with input word `i`
    std::string window();  // the end of the text, which the model sees
    std::unique_ptr<Lm> m_lm;
    std::unique_ptr<GapSearch> m_search;
    std::unique_ptr<WordCorrector> m_corrector;
    Tokens m_punctuation;
    void hintNames();
    Trace m_trace;
    std::set<std::pair<size_t, std::string>> m_traced;  // corrections already reported
    std::vector<std::string> m_listed, m_used;  // m_used: listed names in this text
    std::vector<Correction> m_corrections;
    std::string m_text;
    std::vector<std::string> m_done;   // input words already in m_text
    std::vector<size_t> m_marks;       // m_text.size() after each of them
    std::vector<std::string> m_words;  // corrected input
    int m_stable = 0;          // words decided by the word check
    size_t m_ready = 0;        // words the recogniser will not change
    size_t m_firm = 0;         // of m_done: decided with the full context
    size_t m_shortSize = 0;    // words there were when a decision had less
    size_t m_partner = 0, m_opened = 0;  // the "two" of the list opened at `m_opened`
    bool m_flush = false;
    size_t m_windowStart = 0;
};

}  // namespace sayline
