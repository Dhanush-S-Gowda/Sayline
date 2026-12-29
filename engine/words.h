#pragma once
// Corrects the user's own words where the recogniser misheard them.
//
// 1. Sound: spans of one to three heard words are compared with each listed
//    word by pronunciation (Flite's lexicon and letter-to-sound rules).
// 2. Meaning: the language model scores the sentence with the heard words and
//    with the listed word, which must win by `margin` nats.
// The model only chooses between the two; it never writes text.
// Heard words that already are a listed word are never changed into another
// one; at most they get its capitals.
#include <map>
#include <string>
#include <vector>
#include "lm.h"

namespace sayline {

using Phones = std::vector<std::string>;
Phones phones(const std::string &text);
double soundDistance(const Phones &a, const Phones &b);  // 0 = same sound, 1 = nothing in common
// Entries longer than kMaxListedBytes and all entries after the first kMaxListed
// are left out and counted in `ignored`; blanks and duplicates take no place.
constexpr size_t kMaxListed = 200, kMaxListedBytes = 64;
std::vector<std::string> limitWords(const std::vector<std::string> &entries, int *ignored = nullptr);
// The same for a file: one name per line, '#' starts a comment.
std::vector<std::string> parseWordList(const std::string &fileText, int *ignored = nullptr);
// Sentence shown to the model. A long list does not fit: `first` names then go in front.
std::string nameList(const std::vector<std::string> &words, const std::vector<std::string> &first = {});
bool nameListFits(const std::vector<std::string> &words);

class WordCorrector {
public:
    WordCorrector(Lm &lm, std::vector<std::string> listed);
    void reset() { m_decided.clear(); }
    struct Result { std::vector<std::string> words; int stable; };
    // `stable`: how many words will not change any more. `flush`: decide now.
    Result apply(const std::vector<std::string> &words, int stable, bool flush);
    double maxDistance = 0.35, margin = 2.25, caseMargin = 3.0;
private:
    struct Candidate { double distance; int length; std::string heard, listed, name; };
    bool candidate(const std::vector<std::string> &words, size_t i, Candidate &best);
    // The longest run of words from `i` that already is a listed word, whatever its capitals.
    bool listedAt(const std::vector<std::string> &words, size_t i, Candidate &found) const;
    double gain(const std::vector<std::string> &left, const Candidate &c, const std::string &right);
    const Phones &sound(const std::string &text);
    Lm &m_lm;
    std::vector<std::string> m_listed;
    std::map<std::string, std::vector<std::string>> m_spellings;  // lower case → entries, in file order
    size_t m_longest = 0;  // words in the longest entry
    std::map<std::string, Phones> m_sounds;
    std::map<std::string, bool> m_decided;
};

}  // namespace sayline
