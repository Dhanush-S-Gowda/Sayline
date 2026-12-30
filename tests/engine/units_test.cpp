// Engine functions that need no language model. Expected values come from the
// declarations in engine/*.h, docs/NOTCH_SPEC.md and ordinary English pronunciation.
#include <algorithm>
#include <stdexcept>
#include "check.h"
#include "live_formatter.h"

using namespace sayline;
using Words = std::vector<std::string>;

static void wordList() {
    CHECK_EQ(parseWordList(""), Words{});
    CHECK_EQ(parseWordList("Zorvane\nQuillmere\n"), (Words{"Zorvane", "Quillmere"}));
    // Comments and blank lines are not words.
    CHECK_EQ(parseWordList("# names\n\n  \t\nZorvane\n   # indented comment\n#Quillmere\n"), Words{"Zorvane"});
    // Windows line endings, stray spaces, no final newline.
    CHECK_EQ(parseWordList("  Zorvane \r\nVelmora \t  Prime\r\nQuillmere"),
             (Words{"Zorvane", "Velmora Prime", "Quillmere"}));
    CHECK_EQ(parseWordList("Zorvane\nZorvane\n"), Words{"Zorvane"});
    // Capitals are the user's: two spellings are two entries, neither rewritten.
    CHECK_EQ(parseWordList("VeloxDB\nquillctl\n"), (Words{"VeloxDB", "quillctl"}));
    CHECK_EQ(parseWordList("Z\xc3\xb6rvane\n"), Words{"Z\xc3\xb6rvane"});
}

// "At most 200 listed words of 64 bytes each are used, in file order. Comments,
// blanks and duplicates do not count. The rest is counted."
static void wordLimits() {
    static_assert(kMaxListed == 200 && kMaxListedBytes == 64, "the limits of NOTCH_SPEC");
    const auto name = [](int i) { return "Name" + std::to_string(i); };
    const auto file = [&](int from, int to) {
        std::string s;
        for (int i = from; i <= to; ++i) s += name(i) + "\n";
        return s;
    };
    int ignored = -1;
    auto got = parseWordList(file(1, 200), &ignored);
    CHECK_EQ(got.size(), size_t(200));
    CHECK_EQ(ignored, 0);
    CHECK_EQ(got.back(), name(200));
    got = parseWordList(file(1, 201), &ignored);
    CHECK_EQ(got.size(), size_t(200));
    CHECK_EQ(ignored, 1);
    CHECK_EQ(got.front(), name(1));  // file order: the first 200 win
    CHECK_EQ(got.back(), name(200));
    got = parseWordList(file(1, 5000), &ignored);
    CHECK_EQ(got.size(), size_t(200));
    CHECK_EQ(ignored, 4800);
    // Comments, blank lines and repeated entries take no place and are not counted.
    std::string padded = "# heading\n\n";
    for (int i = 1; i <= 200; ++i) padded += name(i) + "\n  \n# note\n" + name(i) + "\r\n" + name(1) + "\n";
    got = parseWordList(padded + "\n# end\n\n" + name(7) + "\n", &ignored);
    CHECK_EQ(got.size(), size_t(200));
    CHECK_EQ(got.back(), name(200));
    CHECK_EQ(ignored, 0);

    const std::string at(64, 'a'), over(65, 'b');
    got = parseWordList(at + "\n" + over + "\nZorvane\n", &ignored);
    CHECK_EQ(got, (Words{at, "Zorvane"}));
    CHECK_EQ(ignored, 1);
    // The limit is in bytes, not characters: 32 two-byte letters fit, one more byte does not.
    std::string wide;
    for (int i = 0; i < 32; ++i) wide += "\xc3\xa9";
    CHECK_EQ(parseWordList(wide, &ignored), Words{wide});
    CHECK_EQ(ignored, 0);
    CHECK_EQ(parseWordList(wide + "x", &ignored), Words{});
    CHECK_EQ(ignored, 1);
    // Surrounding spaces are not part of the entry.
    CHECK_EQ(parseWordList("   " + at + " \t\r\n", &ignored), Words{at});
    CHECK_EQ(ignored, 0);
    // An entry that is too long takes none of the 200 places.
    got = parseWordList(over + "\n" + file(1, 200), &ignored);
    CHECK_EQ(got.size(), size_t(200));
    CHECK_EQ(got.back(), name(200));
    CHECK_EQ(ignored, 1);
    CHECK_EQ(parseWordList(file(1, 201)).size(), size_t(200));  // the count is optional
}

// A comment is a line whose first visible character is '#'; elsewhere it is part of a word.
static void hashes() {
    CHECK_EQ(parseWordList("C#\nF# minor\n#no\n \t # no\nZorvane #1\n"), (Words{"C#", "F# minor", "Zorvane #1"}));
    int ignored = -1;
    CHECK_EQ(parseWordList("C#\n# c\nC#\n", &ignored), Words{"C#"});
    CHECK_EQ(ignored, 0);
    // A character of several bytes that would cross the limit is not cut in half.
    const std::string crossing = std::string(63, 'a') + "\xc3\xa9";  // 65 bytes
    CHECK_EQ(parseWordList(crossing + "\n", &ignored), Words{});
    CHECK_EQ(ignored, 1);
    std::string euros;
    for (int i = 0; i < 21; ++i) euros += "\xe2\x82\xac";  // 63 bytes
    CHECK_EQ(parseWordList(euros + "a\n", &ignored), Words{euros + "a"});
    CHECK_EQ(ignored, 0);
    CHECK_EQ(parseWordList(euros + "\xe2\x82\xac\n", &ignored), Words{});
    CHECK_EQ(ignored, 1);
    // A large file is taken as a whole.
    std::string big;
    while (big.size() < 1024 * 1024) big += "# padding padding padding padding\n";
    CHECK_EQ(parseWordList(big + "Zorvane"), Words{"Zorvane"});
}

static void corrections() {
    const Words list{"saline = Sayline", "array line = Sayline", "one two three four = Quad", "teh = the", "Zorvane"};
    // A correction line is kept as it is; its right side is a listed word.
    CHECK_EQ(parseWordList("saline  =  Sayline\n"), Words{"saline = Sayline"});
    std::vector<Correction> found;
    CHECK_EQ(listedWords(list, &found), (Words{"Sayline", "Quad", "Zorvane"}));  // "the" is no name
    CHECK_EQ(found.size(), size_t(4));
    // Without " = " a line is a plain word; half a correction is nothing.
    CHECK_EQ(listedWords({"a=b", "x =", "= y", "one two three four five = Six"}), (Words{"a=b"}));
    const std::string left(64, 'a'), right(64, 'B');
    CHECK_EQ(parseWordList(left + " = " + right), Words{left + " = " + right});

    const auto fix = [&](const std::string &s) { return applyCorrections(s, list); };
    CHECK_EQ(fix(""), std::string());
    CHECK_EQ(fix("I use saline daily"), std::string("I use Sayline daily"));
    CHECK_EQ(fix("SALINE, Saline. (saline)"), std::string("Sayline, Sayline. (Sayline)"));
    CHECK_EQ(fix("the Array  Line app"), std::string("the Sayline app"));
    CHECK_EQ(fix("saline's size"), std::string("Sayline's size"));
    CHECK_EQ(fix("one two three four"), std::string("Quad"));
    // Whole words only; punctuation or a line break ends a phrase; spacing stays.
    CHECK_EQ(fix("salines unsaline"), std::string("salines unsaline"));
    CHECK_EQ(fix("an array, line by line"), std::string("an array, line by line"));
    CHECK_EQ(fix("an array\nline"), std::string("an array\nline"));
    CHECK_EQ(fix("  a\n\n1. saline\t"), std::string("  a\n\n1. Sayline\t"));
    // Ordinary words take the capital that was heard.
    CHECK_EQ(fix("Teh end of teh day"), std::string("The end of the day"));
    CHECK_EQ(applyCorrections("saline", Words{}), std::string("saline"));
    CHECK_EQ(applyCorrections("new york", Words{"new = old", "new york = NYC"}), std::string("NYC"));  // the longest
}

static void names() {
    const auto sentence = nameList({"Zorvane", "Velmora Prime"});
    CHECK(sentence.find("Zorvane") != std::string::npos);
    CHECK(sentence.find("Velmora Prime") != std::string::npos);
    CHECK(sentence.find("Zorvane") < sentence.find("Velmora Prime"));
    CHECK_MSG(!sentence.empty() && sentence.back() == '.', "the list is a sentence: " << sentence);
}

static void splitting() {
    CHECK_EQ(splitWords(""), Words{});
    CHECK_EQ(splitWords(" \t\r\n "), Words{});
    CHECK_EQ(splitWords("  one \t two\nthree  "), (Words{"one", "two", "three"}));
    CHECK_EQ(splitWords("caf\xc3\xa9 \xe2\x80\x9cyes\xe2\x80\x9d"), (Words{"caf\xc3\xa9", "\xe2\x80\x9cyes\xe2\x80\x9d"}));
    const Words w{"a", "b", "c"};
    CHECK_EQ(joinWords(w), std::string("a b c"));
    CHECK_EQ(joinWords(w, 1), std::string("b c"));
    CHECK_EQ(joinWords(w, 1, 2), std::string("b"));
    CHECK_EQ(joinWords(w, 3), std::string());
    CHECK_EQ(joinWords(w, 7, 9), std::string());
    CHECK_EQ(joinWords(w, 0, 99), std::string("a b c"));
    CHECK_EQ(joinWords({}), std::string());
}

static void listNumbers() {
    CHECK_EQ(listNumberWords({"one", "open"}), 1);
    CHECK_EQ(listNumberWords({"Two", "close"}), 1);
    CHECK_EQ(listNumberWords({"firstly", "we"}), 1);
    CHECK_EQ(listNumberWords({"third", "item"}), 1);
    CHECK_EQ(listNumberWords({"and", "three", "the"}), 2);
    CHECK_EQ(listNumberWords({}), 0);
    CHECK_EQ(listNumberWords({"and"}), 0);
    CHECK_EQ(listNumberWords({"and", "the"}), 0);
    CHECK_EQ(listNumberWords({"someone", "said"}), 0);
    CHECK_EQ(listNumberWords({"the", "one"}), 0);
}

static void possessives() {
    CHECK_EQ(withoutPossessive("Zorvane's"), std::string("Zorvane"));
    CHECK_EQ(withoutPossessive("Zorvane\xe2\x80\x99s"), std::string("Zorvane"));
    CHECK_EQ(withoutPossessive("Zorvane"), std::string("Zorvane"));
    CHECK_EQ(withoutPossessive("this"), std::string("this"));
    CHECK_EQ(withoutPossessive("s"), std::string("s"));
    CHECK_EQ(withoutPossessive(""), std::string());
}

static void transcripts() {
    CHECK_EQ(transcriptWords(""), Words{});
    CHECK_EQ(transcriptWords("   "), Words{});
    // Punctuation is removed; only the capital at a sentence start is lowered.
    CHECK_EQ(transcriptWords("Hello, world. This is fine."), (Words{"hello", "world", "this", "is", "fine"}));
    CHECK_EQ(transcriptWords("We met Zorvane in May. Then we left."),
             (Words{"we", "met", "Zorvane", "in", "May", "then", "we", "left"}));
    CHECK_EQ(transcriptWords("Really? Yes! Fine."), (Words{"really", "yes", "fine"}));
    // The pronoun keeps its capital, also at a sentence start.
    CHECK_EQ(transcriptWords("I know. I'm here. I\xe2\x80\x99ll go."), (Words{"I", "know", "I'm", "here", "I\xe2\x80\x99ll", "go"}));
    CHECK_EQ(transcriptWords("It is done. It works."), (Words{"it", "is", "done", "it", "works"}));
    // Acronyms keep their capitals.
    CHECK_EQ(transcriptWords("NASA called. GPU prices fell."), (Words{"NASA", "called", "GPU", "prices", "fell"}));
    // Quotes and brackets around words are punctuation; a sentence can end inside them.
    CHECK_EQ(transcriptWords("\"Stop.\" Go now."), (Words{"stop", "go", "now"}));
    CHECK_EQ(transcriptWords("\xe2\x80\x9cStop.\xe2\x80\x9d (Then) \xc2\xab" "go\xc2\xbb"), (Words{"stop", "then", "go"}));
    // Both spellings of an ellipsis end a sentence.
    CHECK_EQ(transcriptWords("Wait... Then go\xe2\x80\xa6 Now."), (Words{"wait", "then", "go", "now"}));
    CHECK_EQ(transcriptWords("Done . Next"), (Words{"done", "next"}));
    CHECK_EQ(transcriptWords("... ! ?"), Words{});
    // Non-ASCII letters pass through whole.
    CHECK_EQ(transcriptWords("the caf\xc3\xa9, na\xc3\xafve \xe2\x80\x9cr\xc3\xa9sum\xc3\xa9\xe2\x80\x9d"),
             (Words{"the", "caf\xc3\xa9", "na\xc3\xafve", "r\xc3\xa9sum\xc3\xa9"}));
    // Apostrophes and hyphens inside a word belong to it.
    CHECK_EQ(transcriptWords("don't use well-known"), (Words{"don't", "use", "well-known"}));
    CHECK_EQ(transcriptWords("it costs 3.50 dollars."), (Words{"it", "costs", "3.50", "dollars"}));
}

static double between(const std::string &a, const std::string &b) { return soundDistance(phones(a), phones(b)); }

static void sounds() {
    CHECK(phones("").empty());
    CHECK(!phones("hello").empty());
    CHECK(phones("Hello") == phones("hello"));
    // Words without vowels are spelled out, so an acronym matches its letters.
    CHECK_EQ(between("STT", "S T T"), 0.0);
    CHECK_EQ(between("night", "knight"), 0.0);
    CHECK_EQ(between("their", "there"), 0.0);
    CHECK_EQ(soundDistance({}, phones("hello")), 1.0);
    CHECK_EQ(soundDistance(phones("hello"), {}), 1.0);
    const Words samples{"zorvane", "zorvain", "quillmere", "banana", "strength", "a", "rain", "Rayne",
                        "cat", "cut", "extraordinarily", "NLP", "42", "caf\xc3\xa9", "don't"};
    for (const auto &a : samples) {
        CHECK_MSG(!phones(a).empty(), "no pronunciation for " << a);
        CHECK_MSG(between(a, a) == 0, "distance of " << a << " to itself is " << between(a, a));
        for (const auto &b : samples) {
            const double d = between(a, b);
            CHECK_MSG(d >= 0 && d <= 1, a << " / " << b << " is " << d);
            CHECK_MSG(d == between(b, a), "asymmetric: " << a << " / " << b);
        }
    }
    // Near words are within the corrector's default threshold (0.35); far words are not.
    CHECK_MSG(between("zorvane", "zorvain") <= 0.35, between("zorvane", "zorvain"));
    CHECK_MSG(between("cat", "cut") <= 0.35, between("cat", "cut"));
    CHECK_MSG(between("rain", "Rayne") <= 0.35, between("rain", "Rayne"));
    CHECK_MSG(between("banana", "strength") > 0.6, between("banana", "strength"));
    CHECK_MSG(between("quillmere", "dog") > 0.6, between("quillmere", "dog"));
    CHECK_MSG(between("zorvane", "zorvain") < between("zorvane", "banana"), "ordering");
}

static void missingModel() {
    // Constructing with a file that is not there must be a catchable error: the
    // controller then falls back to the recogniser's text.
    bool threw = false;
    try { LiveFormatter f("/nonexistent/sayline-no-model.gguf", {}); }
    catch (const std::runtime_error &) { threw = true; }
    catch (...) {}
    CHECK(threw);
}

int main() {
    wordList(); wordLimits(); hashes(); corrections(); names(); splitting(); listNumbers(); possessives(); transcripts(); sounds(); missingModel();
    return finishTests();
}
