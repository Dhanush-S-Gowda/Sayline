#pragma once
// Finds the punctuation that best joins a prefix to the words that follow.
//
// The gap may be any sequence of up to `depth` tokens without letters. For a
// gap g the score is log P(g | prefix) + log P(words | prefix + g): a beam
// search over gap tokens, then exact rescoring of the best (gap, words) pairs.
// The reference, with the reasoning behind it, is model/gap_search.py.
#include <set>
#include <string>
#include <vector>
#include "lm.h"

namespace sayline {

struct GapResult { std::string gap, words; double logprob; };
struct SearchOptions {
    int depth = 2, beam = 8, rescore = 4;
    double margin = 8.0;
    // Added to a gap that ends a sentence: the small model often puts a comma,
    // or nothing, there. Not before "and", "so" and the like, or long spoken
    // sentences get chopped up.
    double sentenceBonus = 0.5;
    // Where "two" may become "2.": anywhere a line starts, or only after punctuation
    // ("meeting is at two" is no list), or not at all.
    enum Numbers { Never, AfterPunctuation, Anywhere } numbers = Anywhere;
};

// How many leading words a list number replaces: "one ..." 1, "and three ..." 2, else 0.
int listNumberWords(const std::vector<std::string> &words);
int listNumber(const std::string &word);  // "two", "second" → 2; other words 0
std::vector<std::string> splitWords(const std::string &text);
std::string joinWords(const std::vector<std::string> &words, size_t from = 0, size_t to = size_t(-1));
std::string withoutPossessive(const std::string &word);
bool isPronounI(const std::string &word);  // I, I'm, I'd ...
// Makes the first letter a capital: ASCII, Latin-1 and Latin Extended-A in
// UTF-8, whatever the locale. Anything else stays as it is.
void capitalize(std::string &word);

class GapSearch {
public:
    explicit GapSearch(Lm &lm);
    // Best first; never empty.
    std::vector<GapResult> search(int slot, const std::string &prefix, const std::string &words, const SearchOptions &options);
    const Tokens &gapTokens() const { return m_vocab; }
    std::set<std::string> keepCase;  // words whose capitals are never changed
private:
    Lm &m_lm;
    Tokens m_vocab, m_digits;
    std::vector<bool> m_leadSpace;
    std::vector<std::string> m_pieces;
};

}  // namespace sayline
