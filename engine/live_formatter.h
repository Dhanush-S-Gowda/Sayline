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
    // `flush`: the speaker paused or stopped, so do not wait for more words.
    void setTranscript(const std::string &text, bool flush);
    bool step();  // one unit of work; false when there is nothing to do for now
    std::string finish();
    const std::string &formatted() const { return m_text; }
    std::string pending() const;  // words not formatted yet
    SearchOptions options;
    double tau = 0.5;      // accept a plain word when it beats punctuation by this many nats
    int lookahead = 4;     // words of right context for a search
private:
    void commit(const std::string &gap, const std::string &word, const std::string &heard = {});
    void rollBack();
    bool listedStartsAt(size_t i) const;  // a listed word begins with input word `i`
    std::string window();  // the end of the text, which the model sees
    std::unique_ptr<Lm> m_lm;
    std::unique_ptr<GapSearch> m_search;
    std::unique_ptr<WordCorrector> m_corrector;
    Tokens m_punctuation;
    void hintNames();
    std::vector<std::string> m_listed, m_used;  // m_used: listed names in this text
    std::vector<Correction> m_corrections;
    std::string m_text;
    std::vector<std::string> m_done;   // input words already in m_text
    std::vector<size_t> m_marks;       // m_text.size() after each of them
    std::vector<std::string> m_words;  // corrected input
    int m_stable = 0;
    bool m_flush = false;
    size_t m_windowStart = 0;
};

}  // namespace sayline
