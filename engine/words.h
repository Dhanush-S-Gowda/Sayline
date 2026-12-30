#pragma once
// Corrects misheard words: the user's own, and ordinary ones that sound alike.
//
// 0. A line "saline = Sayline" in the word list is a correction: whenever the
//    left side is heard, the right side is written. No model is asked.
// 1. Sound: spans of one to three heard words are compared with each listed
//    word by pronunciation (Flite's lexicon and letter-to-sound rules).
// 2. Meaning: the language model scores the sentence with the heard words and
//    with the listed word, which must win by `margin` nats, or `farMargin`
//    when the sounds are further apart. Words that only split the name
//    ("say line") need no model.
// 3. Ordinary words that sound alike ("there"/"their") come from a fixed list of
//    pairs; the model must prefer the other one by a margin in the same way.
// The model only chooses between the two; it never writes text.
// Heard words that already are a listed word are never changed into another
// one; at most they get its capitals.
#include <functional>
#include <map>
#include <set>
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
constexpr size_t kMaxHeardWords = 4;  // on the left of a correction
struct Correction { std::vector<std::string> heard; std::string written; };  // `heard` in lower case
// The names among the entries: plain lines and the right sides of corrections.
// A right side without a capital or digit is ordinary text, not a name.
std::vector<std::string> listedWords(const std::vector<std::string> &entries, std::vector<Correction> *corrections = nullptr);
// The corrections alone, for use without the model: whole words, any capitals.
// Punctuation and spacing stay.
std::string applyCorrections(const std::string &text, const std::vector<Correction> &corrections);
std::string applyCorrections(const std::string &text, const std::vector<std::string> &entries);
// Sentence shown to the model. A long list does not fit: `first` names then go in front.
std::string nameList(const std::vector<std::string> &words, const std::vector<std::string> &first = {});
bool nameListFits(const std::vector<std::string> &words);

// One decision about a word, for those who want to see them (sayline-format --trace).
struct Choice {
    size_t at;                  // word number in the transcript
    const char *kind;           // "listed", "joined", "correction" or "sound"
    std::string heard, written, left, right;  // left and right: what the model was given
    double heardScore = 0, writtenScore = 0, margin = 0;  // log probabilities
    bool scored = false, accepted = false, provisional = false;
};
using Trace = std::function<void(const Choice &)>;

class WordCorrector {
public:
    WordCorrector(Lm &lm, std::vector<std::string> listed);
    void reset() { m_decided.clear(); m_reported.clear(); m_alike.clear(); }
    Trace trace;
    bool traceKept = false;  // also report sound-alikes that were left as heard
    // Ordinary words that sound alike ("there"/"their") are exchanged when the
    // model prefers the other one by this many nats. Same sound / nearly the same.
    double soundMargin = 2.0, nearSoundMargin = 5.0;
    void keep(const std::string &word) { m_keep.insert(word); }  // the user taught it: never exchanged
    struct Result { std::vector<std::string> words; int stable; };
    // `stable`: how many words will not change any more. `flush`: decide now.
    Result apply(const std::vector<std::string> &words, int stable, bool flush);
    double maxDistance = 0.35, margin = 3.5, farMargin = 6.0, caseMargin = 3.0;
    double nearDistance = 0.2;  // up to here `margin` is enough
private:
    struct Candidate { double distance; int length; std::string heard, listed, name; };
    bool candidate(const std::vector<std::string> &words, size_t i, Candidate &best);
    // The longest run of words from `i` that already is a listed word, whatever its capitals.
    bool listedAt(const std::vector<std::string> &words, size_t i, Candidate &found) const;
    std::pair<double, double> scores(const std::string &preamble, const std::string &before, const std::string &heard,
                                     const std::string &written, const std::string &right);
    bool mayBeAlike(const std::string &word) const;
    bool soundAlike(const std::vector<std::string> &before, const std::vector<std::string> &words, size_t i, std::string &written);
    const Phones &sound(const std::string &text);
    Lm &m_lm;
    std::vector<std::string> m_listed;
    std::map<std::string, std::vector<std::string>> m_spellings;  // lower case → entries, in file order
    size_t m_longest = 0;  // words in the longest entry
    std::map<std::string, Phones> m_sounds;
    std::map<std::string, bool> m_decided;
    std::set<std::string> m_reported, m_keep;
    std::map<std::string, std::string> m_alike;  // what a sound-alike became; empty: kept
};

}  // namespace sayline
