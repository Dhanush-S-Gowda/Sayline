// LiveFormatter with the real language model. The central promise (NOTCH_SPEC,
// "Engine"): it never drops, adds or reorders words. It may change punctuation,
// line breaks and the case of a first letter, turn a spoken list number into
// "1.", and replace heard words by a listed word.
#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <random>
#include <thread>
#include "check.h"
#include "live_formatter.h"

using namespace sayline;
using Words = std::vector<std::string>;

// The model threads wait for each other actively: never more of them than cores.
static int cores(int wanted) {
    return std::min(wanted, std::max(1, int(std::thread::hardware_concurrency())));
}

// Runs of letters and digits, as UTF-8. Everything else is punctuation or space.
static Words runs(const std::string &s) {
    Words out;
    std::string run;
    for (size_t i = 0; i < s.size();) {
        const unsigned char b = s[i];
        unsigned c = b; size_t n = 1;
        if (b >= 0xF0) { c = b & 7; n = 4; } else if (b >= 0xE0) { c = b & 15; n = 3; } else if (b >= 0xC0) { c = b & 31; n = 2; }
        n = std::min(n, s.size() - i);
        for (size_t k = 1; k < n; ++k) c = c << 6 | (s[i + k] & 0x3F);
        const bool letter = c < 0x80 ? std::isalnum(int(c)) != 0
            : c >= 0xC0 && !(c >= 0x2000 && c <= 0x2BFF) && !(c >= 0x3000 && c <= 0x303F);
        if (letter) run += s.substr(i, n);
        else if (!run.empty()) { out.push_back(run); run.clear(); }
        i += n;
    }
    if (!run.empty()) out.push_back(run);
    return out;
}

static bool sameButFirstCase(const std::string &a, const std::string &b) {
    if (a == b) return true;
    if (a.size() != b.size() || a.empty()) return false;
    const unsigned char x = a[0], y = b[0];
    if (x < 0x80) return std::tolower(x) == std::tolower(y) && a.compare(1, std::string::npos, b, 1, std::string::npos) == 0;
    // Latin-1 capitals in UTF-8 (É / é): C3 80..9E and C3 A0..BE.
    return a.size() >= 2 && x == 0xC3 && y == 0xC3 && std::abs(int((unsigned char)a[1]) - int((unsigned char)b[1])) == 32
        && a.compare(2, std::string::npos, b, 2, std::string::npos) == 0;
}

static int spokenNumber(std::string w) {
    for (char &c : w) c = char(std::tolower((unsigned char)c));
    static const std::map<std::string, int> m = [] {
        std::map<std::string, int> r{{"firstly", 1}, {"secondly", 2}, {"thirdly", 3}, {"fourthly", 4}, {"fifthly", 5}};
        const char *cards[] = {"one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten"};
        const char *ords[] = {"first", "second", "third", "fourth", "fifth", "sixth", "seventh", "eighth", "ninth", "tenth"};
        for (int i = 0; i < 10; ++i) { r[cards[i]] = i + 1; r[ords[i]] = i + 1; }
        return r;
    }();
    const auto it = m.find(w);
    return it == m.end() ? 0 : it->second;
}

// Is `digit` written in `out` as a list marker, "3."?
static bool marker(const std::string &out, const std::string &digit) {
    for (size_t p = out.find(digit + "."); p != std::string::npos; p = out.find(digit + ".", p + 1))
        if (p == 0 || out[p - 1] == '\n') return true;
    return false;
}

// "" if `out` keeps the words of `in`, else a description of the first difference.
static std::string difference(const std::string &in, const std::string &out) {
    const Words a = runs(in), b = runs(out);
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (sameButFirstCase(a[i], b[j])) { ++i; ++j; continue; }
        // "one ..." -> "1. ...", "and three ..." -> "3. ..."
        size_t k = i;
        if (a[k] == "and" || a[k] == "And") ++k;
        if (k < a.size() && spokenNumber(a[k]) && b[j] == std::to_string(spokenNumber(a[k])) && marker(out, b[j])) {
            i = k + 1; ++j; continue;
        }
        break;
    }
    if (i == a.size() && j == b.size()) return {};
    std::string d = "word " + std::to_string(i) + ": heard \"" + (i < a.size() ? a[i] : "<end>")
        + "\", shown \"" + (j < b.size() ? b[j] : "<end>") + "\" (" + std::to_string(a.size()) + " vs "
        + std::to_string(b.size()) + " words)";
    return d + "\n    in:  " + in.substr(0, 300) + "\n    out: " + out.substr(0, 300);
}
#define CHECK_WORDS(in, out) do { const auto d_ = difference(in, out); CHECK_MSG(d_.empty(), d_); } while (0)

static void drain(LiveFormatter &f) {
    int steps = 0;
    while (f.step())
        if (++steps > 20000) { CHECK_MSG(false, "step() never returns false"); std::exit(finishTests()); }
}
static std::string whole(LiveFormatter &f, const std::string &text) {
    f.reset();
    f.setTranscript(text, true);
    drain(f);
    CHECK_MSG(runs(f.pending()).empty(), "words left pending after a flush: " << f.pending() << " of " << text);
    return f.finish();
}
static std::string shown(const LiveFormatter &f) { return f.formatted() + " " + f.pending(); }
// Feed one more word at a time, checking the invariant after every update.
// `canon` folds away the replacements a word list is allowed to make.
static std::string wordByWord(LiveFormatter &f, const std::string &text,
                              std::string (*canon)(const std::string &) = [](const std::string &s) { return s; }) {
    f.reset();
    const auto words = splitWords(text);
    std::string prefix;
    for (const auto &w : words) {
        prefix += (prefix.empty() ? "" : " ") + w;
        f.setTranscript(prefix, false);
        drain(f);
        CHECK_WORDS(canon(prefix), canon(shown(f)));
    }
    f.setTranscript(text, true);
    drain(f);
    return f.finish();
}

static const Words &texts() {
    static const Words t{
        "hello how are you doing today",
        "i think we should ship it on friday what do you think",
        "the meeting is at noon bring your laptop and the charger",
        "here are the steps one open the app two press the button three start talking",
        "first we measure then we cut and third we glue the parts together",
        "no no no no no that that is not what i meant",
        "i paid 42 dollars for 3 tickets on 5 may 2024 at 10 30",
        "the caf\xc3\xa9 near the r\xc3\xa9sum\xc3\xa9 office serves cr\xc3\xa8me br\xc3\xbbl\xc3\xa9" "e and jalape\xc3\xb1os",
        "the sign said \xe2\x80\x9cno entry\xe2\x80\x9d so we turned around",
        "send the report to the team by email and then call me back",
        "don't forget it's the user's own file isn't it",
        "she asked whether the server was running and he said it was not",
        "we need milk eggs bread and butter from the store",
        "if it rains tomorrow we will stay inside otherwise we go hiking",
        "open the terminal type the command and wait for the build to finish",
        "thank you very much for your help see you next week",
        "the version is 2.5 and the file is called main.cpp in the src folder",
        "um so basically yeah i was i was going to say that",
    };
    return t;
}

static void invariant(const std::string &model) {
    LiveFormatter f(model, {}, cores(2));
    for (const auto &t : texts()) CHECK_WORDS(t, whole(f, t));
    // The recogniser's own punctuation and sentence capitals must not cost words.
    const std::string punctuated = "Hello there. How are you? I'm fine, thanks... See you!";
    CHECK_WORDS(punctuated, whole(f, punctuated));
}

static void incremental(const std::string &model) {
    LiveFormatter f(model, {}, cores(2));
    for (size_t i = 0; i < 8; ++i) CHECK_WORDS(texts()[i], wordByWord(f, texts()[i]));
    // However the text is split into updates, nothing is lost or repeated.
    const std::string t = texts()[1] + " " + texts()[9] + " " + texts()[14];
    const auto words = splitWords(t);
    for (size_t chunk : {3u, 7u, 13u}) {
        f.reset();
        for (size_t n = chunk; n < words.size(); n += chunk) {
            const auto prefix = joinWords(words, 0, n);
            f.setTranscript(prefix, false); drain(f);
            f.setTranscript(prefix, false); drain(f);  // an unchanged update is harmless
            CHECK_WORDS(prefix, shown(f));
        }
        f.setTranscript(t, true); drain(f);
        CHECK_WORDS(t, f.finish());
    }
    // A pause (flush) in the middle, then more speech.
    f.reset();
    f.setTranscript("we are almost there", true); drain(f);
    CHECK_WORDS("we are almost there", shown(f));
    f.setTranscript("we are almost there just one more street", true); drain(f);
    CHECK_WORDS("we are almost there just one more street", f.finish());
}

static void revisions(const std::string &model) {
    LiveFormatter f(model, {}, cores(2));
    const Words history{
        "i want to sea",
        "i want to see the",
        "i want to see the resorts of the test",
        "i want to see the results of the test today because they matter",
        "eye want to see the results of the test today because they matter a lot",  // the first word changes
        "we want to see all results of the test",                                   // shorter, and early words change
        "we",
        "",
        "we want to see the results",
        "we want to see the results before lunch so we can decide what to do next",
    };
    f.reset();
    for (const auto &h : history) {
        f.setTranscript(h, false); drain(f);
        CHECK_WORDS(h, shown(f));
    }
    f.setTranscript(history.back(), true); drain(f);
    CHECK_WORDS(history.back(), f.finish());
    // A very early word changes after much text has been formatted.
    std::string body;
    for (size_t i = 0; i < 6; ++i) body += " " + texts()[i];
    f.reset();
    f.setTranscript("alpha" + body, true); drain(f);
    CHECK_WORDS("alpha" + body, shown(f));
    f.setTranscript("omega" + body, true); drain(f);
    CHECK_WORDS("omega" + body, f.finish());
}

static void edges(const std::string &model) {
    LiveFormatter f(model, {}, cores(2));
    for (const char *empty : {"", "   ", "... . !"}) {
        f.reset(); f.setTranscript(empty, true);
        CHECK(!f.step());
        CHECK_EQ(f.formatted(), std::string());
        CHECK_EQ(f.pending(), std::string());
        CHECK_EQ(f.finish(), std::string());
    }
    for (const char *one : {"hello", "I", "NASA", "42", "caf\xc3\xa9", "\xc3\x89" "clair", "a"}) CHECK_WORDS(one, whole(f, one));
    CHECK_WORDS(std::string("test test test test test test test test"), whole(f, "test test test test test test test test"));
    const Words odd{
        "<b>bold</b> and <img src=x onerror=alert(1)> here",
        "see [the link](file) or **stars** and `code` & more",
        "a <|endoftext|> marker and <|im_start|> another one",
        std::string("bell\x07 and escape\x1b[31m and nul\0 inside", 37),
        "back\\slash and percent %s %n {0} $HOME \"quotes\"",
        "emoji \xf0\x9f\x98\x80 and \xe6\x9d\xb1\xe4\xba\xac stay",
        "zero\xe2\x80\x8bwidth and right\xe2\x80\xaeleft marks",
    };
    for (const auto &t : odd) { CHECK_WORDS(t, whole(f, t)); CHECK_WORDS(t, wordByWord(f, t)); }
    // A single enormous word must not crash or be cut.
    const std::string huge(2000, 'z');
    CHECK_WORDS(huge + " end", whole(f, huge + " end"));
    CHECK_WORDS(huge + " end", wordByWord(f, huge + " end"));
    // Several endless words in one text, and ordinary dictation still works afterwards.
    const std::string many = "start " + std::string(2000, 'z') + " middle " + std::string(3000, 'q') + " "
        + std::string(5000, 'x') + " then " + std::string(2500, '7') + " finish the sentence here";
    CHECK_WORDS(many, whole(f, many));
    CHECK_WORDS(many, wordByWord(f, many));
    CHECK_WORDS(texts()[0], whole(f, texts()[0]));
    // Next to a listed word, which must still be written the listed way.
    LiveFormatter named(model, {"Zorvane"}, cores(2));
    for (const auto &t : {huge + " zorvane " + huge, "please ask zorvane about " + huge + " today"}) {
        for (const auto &out : {whole(named, t), wordByWord(named, t)}) {
            CHECK_WORDS(t, out);
            CHECK_MSG(out.find("Zorvane") != std::string::npos, "listed word lost: " << out.substr(0, 100));
        }
    }
}

static void sessions(const std::string &model) {
    const std::string secret = "the zanzibar password is swordfish and nobody else should ever read it";
    const std::string next = "please water the plants before you leave the house";
    LiveFormatter fresh(model, {"Zorvane"}, cores(2));
    const auto expected = whole(fresh, next);
    LiveFormatter used(model, {"Zorvane"}, cores(2));
    CHECK_WORDS(secret, whole(used, secret));
    // Abandon a session half way, as the controller does on cancel.
    used.reset(); used.setTranscript(secret, false); used.step();
    used.reset();
    CHECK_EQ(used.formatted(), std::string());
    CHECK_EQ(used.pending(), std::string());
    CHECK_EQ(used.finish(), std::string());
    used.setTranscript(next, true); drain(used);
    const auto got = used.finish();
    CHECK_WORDS(next, got);
    CHECK_EQ(got, expected);  // nothing of the earlier session changes this one
    CHECK(got.find("swordfish") == std::string::npos);
}

static void determinism(const std::string &model) {
    LiveFormatter a(model, {"Zorvane"}, cores(2)), b(model, {"Zorvane"}, cores(2));
    for (size_t i = 0; i < 6; ++i) {
        const auto first = whole(a, texts()[i]);
        CHECK_EQ(whole(b, texts()[i]), first);
        CHECK_EQ(whole(a, texts()[i]), first);
        const auto live = wordByWord(a, texts()[i]);
        CHECK_EQ(wordByWord(b, texts()[i]), live);
    }
}

static void longText(const std::string &model) {
    // Deterministic, varied filler: sentences from texts() in a fixed shuffled order.
    Words all;
    for (size_t i = 0; all.size() < 1520; ++i)
        for (const auto &w : splitWords(texts()[(i * 7 + i / texts().size()) % texts().size()])) all.push_back(w);
    LiveFormatter f(model, {}, cores(4));
    f.reset();
    constexpr size_t kChunk = 10;
    std::vector<double> seconds, tokens;
    std::string prefix;
    size_t previous = 0;
    for (size_t n = 0; n < all.size();) {
        const size_t end = std::min(n + kChunk, all.size());
        for (; n < end; ++n) prefix += (prefix.empty() ? "" : " ") + all[n];
        const auto t = std::chrono::steady_clock::now();
        const size_t before = f.work();
        f.setTranscript(prefix, false);
        drain(f);
        tokens.push_back(double(f.work() - before));
        seconds.push_back(std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
        CHECK_MSG(f.formatted().size() >= previous, "formatted text shrank while words were only appended");
        previous = f.formatted().size();
        // The formatter keeps up: it does not let undecided words pile up.
        CHECK_MSG(splitWords(f.pending()).size() <= 8, "pending grew to " << splitWords(f.pending()).size() << " at word " << n);
    }
    f.setTranscript(prefix, true); drain(f);
    CHECK_WORDS(prefix, f.finish());
    // Cost per word must not grow with the length. Compare two late stretches, after
    // the context window has filled: words 400-750 and words 1150-1500.
    // Work, not time: other jobs on a shared machine change the time.
    double early = 0, late = 0, earlySeconds = 0, lateSeconds = 0;
    for (size_t i = 40; i < 75; ++i) { early += tokens[i]; earlySeconds += seconds[i]; }
    for (size_t i = 115; i < 150; ++i) { late += tokens[i]; lateSeconds += seconds[i]; }
    std::cerr << "350 words: early " << early << " tokens, " << earlySeconds << " s; late " << late << " tokens, "
              << lateSeconds << " s" << std::endl;
    CHECK_MSG(early > 0 && late < early * 1.5, "slows down with length: " << early << " -> " << late << " tokens");
}

// The only replacements the listed-word cases may make: these heard spellings
// by the listed word. Everything else must be kept word for word.
static std::string canonListed(const std::string &s) {
    std::string out = s;
    for (char &c : out) c = char(std::tolower((unsigned char)c));
    for (const auto &[heard, word] : std::map<std::string, std::string>{{"zor vain", "zorvane"}, {"quill mere", "quillmere"}})
        for (size_t p; (p = out.find(heard)) != std::string::npos;) out.replace(p, heard.size(), word);
    return out;
}

static void listed(const std::string &model) {
    const Words list{"Zorvane", "Quillmere", "VeloxDB", "quillctl", "Velmora Prime", "Rayne"};
    LiveFormatter f(model, list, cores(2));
    const auto has = [&](const std::string &in, const std::string &want) {
        const auto out = whole(f, in);
        CHECK_MSG(out.find(want) != std::string::npos, "expected \"" << want << "\" in \"" << out << "\" from \"" << in << "\"");
        const auto live = wordByWord(f, in, canonListed);
        CHECK_WORDS(canonListed(in), canonListed(live));
        CHECK_WORDS(canonListed(in), canonListed(out));
        CHECK_MSG(live.find(want) != std::string::npos, "live: expected \"" << want << "\" in \"" << live << "\" from \"" << in << "\"");
        return out;
    };
    // Listed words keep exactly the capitals of the list, wherever they stand.
    has("please send the notes to zorvane before the meeting", "Zorvane");
    has("the data lives in veloxdb on the second server", "VeloxDB");
    has("quillctl is the tool we use to restart the service", "quillctl");  // not capitalised at a sentence start
    has("i tried it again. quillctl failed", "quillctl");
    has("we are flying to velmora prime next spring", "Velmora Prime");
    has("this is Zorvane's laptop not mine", "Zorvane's");
    // Near-sounding words in a clear context are replaced.
    const auto a = has("i sent the email to my colleague zor vain yesterday", "Zorvane");
    CHECK_MSG(a.find("vain ") == std::string::npos, a);
    has("my friend quill mere is coming over for dinner tonight", "Quillmere");
    // Ordinary words in a clear context are not.
    for (const char *t : {"i forgot my umbrella and it started to rain on the way home",
                          "the farmers hope for rain after the long dry summer",
                          "the sun is shining and the sky is blue today"}) {
        const auto out = whole(f, t);
        CHECK_WORDS(std::string(t), out);
        CHECK_MSG(out.find("Rayne") == std::string::npos, "ordinary word replaced: " << out);
    }
    // Words that sound like nothing in the list are untouched.
    for (size_t i = 0; i < 6; ++i) CHECK_WORDS(texts()[i], whole(f, texts()[i]));
}

// Spoken punctuation is removed: command phrases are words like any other.
static void commands(const std::string &model) {
    LiveFormatter f(model, {}, cores(2));
    for (const char *t : {"hello comma world full stop new line",
                          "open bracket note close bracket new paragraph question mark",
                          "start key point first next point second stop key point",
                          "caps lock on hello backspace literal comma zero point two"}) {
        CHECK_WORDS(std::string(t), whole(f, t));
        CHECK_WORDS(std::string(t), wordByWord(f, t));
    }
}

// The largest list allowed: 200 names, and the one that matters is the last.
static void fullList(const std::string &model) {
    const char *first[] = {"Brelam", "Caskon", "Dornev", "Elvik", "Fenrow", "Gaultim", "Heskar", "Ivrim", "Jorund", "Kelmar"};
    const char *second[] = {"abrin", "ondel", "ursty", "imora", "ettlin", "ograf", "uvane", "allix", "emond", "iskar",
                            "oreth", "undal", "avik", "ellum", "ibbet", "ozzar", "arvo", "einer", "olph", "usk"};
    std::string file;
    for (const auto *a : first)
        for (const auto *b : second) file += std::string(a) + b + "\n";
    file.erase(file.rfind('\n', file.size() - 2) + 1);  // make room for the last entry
    int ignored = -1;
    const auto list = parseWordList(file + "Zorvane\n", &ignored);
    CHECK_EQ(list.size(), size_t(200));
    CHECK_EQ(ignored, 0);
    CHECK_EQ(list.back(), std::string("Zorvane"));
    LiveFormatter f(model, list, cores(2));
    for (const std::string t : {"i sent the email to my colleague zor vain yesterday",
                                "please send the notes to zorvane before the meeting"}) {
        for (const auto &out : {whole(f, t), wordByWord(f, t, canonListed)}) {
            CHECK_MSG(out.find("Zorvane") != std::string::npos, "not corrected: " << out);
            CHECK_WORDS(canonListed(t), canonListed(out));
        }
    }
    for (size_t i = 0; i < 8; ++i) {
        CHECK_WORDS(texts()[i], whole(f, texts()[i]));
        CHECK_WORDS(texts()[i], wordByWord(f, texts()[i]));
    }
    // The longest allowed entries must not overfill the model either.
    std::vector<std::string> wide;
    for (int i = 0; i < 200; ++i) wide.push_back(std::string(61, char('b' + i % 20)) + std::to_string(100 + i));
    LiveFormatter big(model, wide, cores(2));
    for (size_t i = 0; i < 3; ++i) CHECK_WORDS(texts()[i], whole(big, texts()[i]));
    CHECK_WORDS("please ask " + wide.back() + " today", whole(big, "please ask " + wide.back() + " today"));
}

// Random word sequences with a fixed seed. std::mt19937 gives the same numbers
// everywhere; the standard distributions do not, so they are not used.
static void randomWords(const std::string &model) {
    const Words pool{"the", "a", "and", "of", "to", "we", "you", "it", "is", "was", "one", "two", "three", "first",
        "second", "comma", "period", "new", "line", "I", "I'm", "don't", "NASA", "GPU", "iPhone", "McDonald", "eBay",
        "London", "monday", "42", "7", "caf\xc3\xa9", "na\xc3\xafve", "\xc3\x89mile", "\xc3\xbc" "ber",
        "\xce\xb1\xce\xb2\xce\xb3", "\xd0\xbc\xd0\xb8\xd1\x80", "\xe6\x9d\xb1\xe4\xba\xac",
        "\xf0\x9f\x98\x80", "r2d2", "ok", "yeah", "um", "meeting", "tomorrow", "because", "however", "why", "how"};
    std::mt19937 rng(20260501);
    const auto word = [&] { return pool[rng() % pool.size()]; };
    const auto text = [&](size_t n) {
        std::string t;
        for (size_t i = 0; i < n; ++i) t += (i ? " " : "") + word();
        return t;
    };
    LiveFormatter f(model, {}, cores(2));
    for (int i = 0; i < 6; ++i) {
        const auto t = text(1 + rng() % 30);
        CHECK_WORDS(t, whole(f, t));
    }
    // Arbitrary splits into updates, with pauses (flush) at arbitrary places.
    for (int i = 0; i < 3; ++i) {
        const auto t = text(25 + rng() % 20);
        const auto words = splitWords(t);
        f.reset();
        for (size_t n = 1 + rng() % 6; n < words.size(); n += 1 + rng() % 9) {
            const auto prefix = joinWords(words, 0, n);
            f.setTranscript(prefix, rng() % 4 == 0);
            if (rng() % 3) drain(f); else f.step();  // the next words can arrive before it is done
        }
        f.setTranscript(t, true); drain(f);
        CHECK_WORDS(t, f.finish());
    }
    // Revisions: words change, disappear and appear anywhere.
    Words live = splitWords(text(12));
    f.reset();
    for (int i = 0; i < 25; ++i) {
        const size_t at = rng() % (live.size() + 1);
        switch (rng() % 4) {
        case 0: if (at < live.size()) live[at] = word(); break;
        case 1: if (at < live.size()) live.erase(live.begin() + long(at)); break;
        case 2: live.insert(live.begin() + long(at), word()); break;
        default: live.push_back(word()); live.push_back(word()); break;
        }
        const auto t = joinWords(live);
        f.setTranscript(t, false); drain(f);
        CHECK_WORDS(t, shown(f));
    }
    const auto last = joinWords(live);
    f.setTranscript(last, true); drain(f);
    CHECK_WORDS(last, f.finish());
}

static std::string lower(const std::string &in) {
    std::string s = in;
    for (char &c : s) c = char(std::tolower((unsigned char)c));
    return s;
}

// "A heard word that is itself listed is never replaced by another listed word."
static void heardListed(const std::string &model) {
    struct Case { Words list; std::string heard; };
    const std::vector<Case> cases{
        // exact, among look-alikes
        {{"Brennan", "Brennen"}, "please ask brennen to call me today"},
        {{"Brennan", "Brennen"}, "please ask brennan to call me today"},
        {{"Zorvane", "Zorvain"}, "i sent the email to my colleague zorvain yesterday"},
        {{"Zorvain", "Zorvane"}, "i sent the email to my colleague zorvane yesterday"},
        // same sound, different spelling
        {{"Rayne", "Rain"}, "i sent the email to my colleague rain yesterday"},
        {{"Rayne", "Rain"}, "i sent the email to my colleague rayne yesterday"},
        {{"John", "Jon"}, "my friend jon is coming over for dinner"},
        {{"Jon", "John"}, "my friend john is coming over for dinner"},
        {{"Claire", "Clare"}, "tell clare the meeting moved to friday"},
        // possessive
        {{"Zorvane", "Zorvain"}, "this is zorvain's laptop not mine"},
        {{"Brennan", "Brennen"}, "we took brennen's car to the office"},
        // several words
        {{"Velmora Prime", "Velmira Prime"}, "we are flying to velmira prime next spring"},
        {{"Velmira Prime", "Velmora Prime"}, "we are flying to velmora prime next spring"},
        {{"Mark Jansen", "Marc"}, "i spoke with marc jansen about the report"},
        {{"Anne Marie", "Ann"}, "please ask ann marie to join us"},
    };
    for (const auto &c : cases) {
        LiveFormatter f(model, c.list, cores(2));
        for (const auto &out : {whole(f, c.heard), wordByWord(f, c.heard, lower)})
            CHECK_WORDS(lower(c.heard), lower(out));
    }
    // Recognised as listed, it is written with the capitals of the list.
    LiveFormatter f(model, {"quillctl", "VeloxDB", "iOS"}, cores(2));
    for (const char *t : {"quillctl failed again this morning", "Quillctl failed again this morning",
                          "please restart QUILLCTL now"}) {
        const auto out = whole(f, t);
        CHECK_MSG(out.find("quillctl") != std::string::npos, "capitals of the list lost: " << out);
    }
    for (const char *t : {"veloxdb is down", "we moved to Veloxdb last week"}) {
        const auto out = whole(f, t);
        CHECK_MSG(out.find("VeloxDB") != std::string::npos, "capitals of the list lost: " << out);
    }
    const auto ios = whole(f, "ios is what the phone runs");
    CHECK_MSG(ios.compare(0, 3, "iOS") == 0, "capitals of the list lost: " << ios);
}

// Entries past 200, or longer than 64 bytes, are not used by the formatter either.
static void unusedEntries(const std::string &model) {
    Words list;
    for (int i = 0; i < 200; ++i) list.push_back("Filler" + std::to_string(i));
    list.push_back("QuillCTL");
    const std::string tooLong = "Zorv" + std::string(59, 'a') + "NE";  // 65 bytes
    CHECK_EQ(tooLong.size(), size_t(65));
    list.push_back(tooLong);
    LiveFormatter f(model, list, cores(2));
    const std::string t = "please restart quillctl before lunch";
    const auto out = whole(f, t);
    CHECK_WORDS(t, out);
    CHECK_MSG(out.find("QuillCTL") == std::string::npos, "the 201st entry was used: " << out);
    LiveFormatter g(model, {tooLong}, cores(2));
    const std::string u = "please ask " + lower(tooLong) + " today";
    const auto got = whole(g, u);
    CHECK_WORDS(u, got);
    CHECK_MSG(got.find(tooLong) == std::string::npos, "an entry of 65 bytes was used: " << got);
}

// Only a spoken number that STARTS a list item may become a digit.
static void listItems(const std::string &model) {
    LiveFormatter f(model, {}, cores(2));
    for (const char *t : {"i have one dog and two cats", "she came first in the second race",
                          "no one knows which of the three it was"}) {
        const auto out = whole(f, t);
        CHECK_MSG(runs(lower(out)) == runs(t), "a number inside a sentence was rewritten: " << out);
    }
    int numbered = 0;
    for (const char *t : {"here are the steps one open the app two press the button three start talking",
                          "my goals. first finish the report. second send it to the team. third go home",
                          "shopping list one milk two eggs three bread",
                          "there are two options. one we wait. two we ship today"}) {
        const auto out = whole(f, t);
        CHECK_WORDS(std::string(t), out);
        std::cerr << "  list: " << out << std::endl;
        if (out.find("\n1. ") != std::string::npos && out.find("\n2. ") != std::string::npos) ++numbered;
    }
    CHECK_MSG(numbered >= 1, "no clearly dictated list was ever numbered");
}

// "A list item is written `1. Text`": one space after the marker, then a capital,
// unless a listed word says otherwise. The inputs hold no digits, so every number
// in an output is a list marker. Returns how many markers had text behind them.
static int markers(const std::string &out, const Words &list) {
    int seen = 0;
    for (size_t i = 0; i < out.size();) {
        if (!std::isdigit((unsigned char)out[i])) { ++i; continue; }
        const size_t start = i;
        while (i < out.size() && std::isdigit((unsigned char)out[i])) ++i;
        const std::string where = "marker at " + std::to_string(start) + " of \"" + out + "\"";
        CHECK_MSG(start == 0 || out[start - 1] == '\n', "not at the start of a line: " << where);
        if (i == out.size() || out.substr(i) == ".") break;  // the item is still to come
        CHECK_MSG(out[i] == '.', "no full stop after the number: " << where);
        if (i + 1 >= out.size()) break;
        const size_t text = i + 2;
        const bool oneSpace = out[i + 1] == ' ' && text < out.size() && !std::isspace((unsigned char)out[text])
            && !std::ispunct((unsigned char)out[text]);
        CHECK_MSG(oneSpace, "not exactly one space and then the text: " << where);
        if (!oneSpace) continue;
        ++seen;
        bool listed = false;
        for (const auto &w : list) listed = listed || out.compare(text, w.size(), w) == 0;
        if (listed) continue;
        const unsigned char a = out[text], b = text + 1 < out.size() ? out[text + 1] : 0;
        const bool small = std::islower(a) || (a == 0xC3 && b >= 0xA0 && b != 0xB7);
        CHECK_MSG(!small, "the item does not start with a capital: " << where);
        for (const auto &w : list)
            CHECK_MSG(lower(out.substr(text, w.size())) != lower(w), "capitals of the list lost: " << where);
    }
    return seen;
}

static void listFormat(const std::string &model) {
    const Words list{"quillctl", "iOS"};
    LiveFormatter f(model, list, cores(2));
    int total = 0;
    for (const std::string t : {
             "here are the steps one open the app two press the button three start talking",
             "Here are the steps. One, open the app. Two, press the button. Three, start talking.",
             "my goals. first finish the report. second send it to the team. third go home",
             "My goals: first, finish the report, second, send it to the team, and third, go home.",
             "shopping list one. milk. two. eggs. three. bread.",
             "there are two options one, we wait two, we ship today",
             "to do first quillctl restart second iOS update third \xc3\xa9" "clairs from the bakery"}) {
        const auto out = whole(f, t);
        CHECK_WORDS(t, out);
        std::cerr << "  whole: " << out << std::endl;
        total += markers(out, list);
        // Word by word: what is already formatted obeys the rule at every update.
        f.reset();
        const auto words = splitWords(t);
        for (size_t n = 1; n <= words.size(); ++n) {
            f.setTranscript(joinWords(words, 0, n), n == words.size()); drain(f);
            const int before = g_failures;
            markers(f.formatted(), list);
            if (g_failures != before) break;  // one report per input is enough
        }
        const auto live = f.finish();
        CHECK_WORDS(t, live);
        std::cerr << "  live:  " << live << std::endl;
        total += markers(live, list);
    }
    std::cerr << total << " list markers checked" << std::endl;
}

// Short dictations where the punctuation is beyond dispute. Each case states
// the substrings a correct result must contain ('^' anchors the start, '$' the end).
// "saline = Sayline" is always applied, however the words arrive.
static void corrected(const std::string &model) {
    LiveFormatter f(model, {"saline = Sayline", "array line = Sayline"}, cores(2));
    for (const char *text : {"we use saline at work", "the array line app is fast", "Saline is what I built"}) {
        for (const auto &out : {whole(f, text), wordByWord(f, text, [](const std::string &s) {
                 return applyCorrections(s, Words{"saline = Sayline", "array line = Sayline"}); })}) {
            CHECK_MSG(out.find("Sayline") != std::string::npos, out);
            CHECK_MSG(out.find("aline") == std::string::npos && out.find("rray") == std::string::npos, out);
        }
    }
}

// A list number needs a list: "two" alone, or "one" without punctuation before it, stays.
static void numbers(const std::string &model) {
    LiveFormatter f(model, {"Sayline"}, cores(2));
    for (const char *text : {"the meeting is at two bring your laptop", "I handed it to two people",
                             "we moved from speech to text two a new pipeline"}) {
        const auto out = whole(f, text);
        CHECK_MSG(out.find("2.") == std::string::npos, out);
    }
    // The name split in two is the name, whatever the model thinks.
    const auto out = whole(f, "we are building say line for linux");
    CHECK_MSG(out.find("Sayline") != std::string::npos, out);
}

// The sentence that leaves a list starts a paragraph; no capital inside a sentence.
static void listEnd(const std::string &model) {
    LiveFormatter f(model, {}, cores(2));
    const std::string list = "we need to do the following one update the documentation two test the installer on a clean machine ";
    for (const char *closing : {"these are all the things we have to do", "overall it should not take long",
                                "so finally we can ship it"}) {
        const auto text = list + closing;
        for (const auto &out : {whole(f, text), wordByWord(f, text)}) {
            CHECK_WORDS(text, out);
            const auto at = out.find("\n\n", out.find("2."));
            CHECK_MSG(at != std::string::npos, out);
        }
    }
    const auto text = std::string("this makes it possible for us to format the text on the now there are a couple of disadvantages");
    for (const auto &out : {whole(f, text), wordByWord(f, text)})
        CHECK_MSG(out.find("the Now") == std::string::npos, out);
}

static void quality(const std::string &model) {
    struct Case { const char *in; Words want; };
    const std::vector<Case> cases{
        {"what time is it", {"^What", "it?$"}},
        {"where did you put my keys", {"^Where", "keys?$"}},
        {"how much does this cost", {"^How", "cost?$"}},
        {"do you want some coffee", {"^Do", "coffee?$"}},
        {"the meeting starts at nine o'clock", {"^The", "o'clock.$"}},
        {"i will send you the file tomorrow morning", {"^I will", "morning.$"}},
        {"we bought apples oranges and bananas", {"apples,", "bananas.$"}},
        {"my name is john and i live in london", {"^My", "London.$"}},
        {"the cat sat on the mat the dog slept by the door", {"mat. The", "door.$"}},
        {"can you help me with this please", {"^Can", "?$"}},
        {"thank you for your time", {"^Thank", "time.$"}},
        {"this is the end of the report", {"^This", "report.$"}},
    };
    LiveFormatter f(model, {}, cores(2));
    int total = 0, met = 0;
    for (const auto &c : cases) {
        const auto out = whole(f, c.in);
        CHECK_WORDS(std::string(c.in), out);
        for (std::string w : c.want) {
            const bool front = !w.empty() && w.front() == '^', back = !w.empty() && w.back() == '$';
            if (front) w.erase(0, 1);
            if (back) w.pop_back();
            const bool ok = front ? out.compare(0, w.size(), w) == 0
                : back ? out.size() >= w.size() && out.compare(out.size() - w.size(), w.size(), w) == 0
                : out.find(w) != std::string::npos;
            ++total; met += ok;
            if (!ok) std::cerr << "  not met: \"" << w << "\" in \"" << out << "\"" << std::endl;
        }
    }
    // Stated minimum: 80% of the indisputable marks and capitals.
    std::cerr << "quality " << met << "/" << total << std::endl;
    CHECK_MSG(met * 100 >= total * 80, "quality " << met << "/" << total << " is below 80%");
}

// Nothing is written before 4 following words exist, except in a pause, and
// what a pause decided is decided again once there are more words.
static void context(const std::string &model) {
    LiveFormatter f(model, {}, cores(2));
    // No place here may be written in two ways that score almost the same: processors round differently.
    const std::string text = "the new version of the program works on both of the machines in our office "
                             "where did you put the keys to the front door of the building";
    const auto words = splitWords(text);
    f.reset();
    std::string previous;
    for (size_t n = 1; n <= words.size(); ++n) {
        f.setTranscript(joinWords(words, 0, n), false); drain(f);
        CHECK_MSG(runs(f.formatted()).size() + 4 <= std::max<size_t>(n, 4), "wrote too early at word " << n << ": " << f.formatted());
        CHECK_MSG(f.formatted().compare(0, previous.size(), previous) == 0, "committed text changed: " << previous);
        previous = f.formatted();
    }
    f.setTranscript(text, true); drain(f);
    const auto once = f.finish();
    CHECK_EQ(once, std::string("The new version of the program works on both of the machines in our office. "
                               "Where did you put the keys to the front door of the building?"));
    for (size_t at : {size_t(3), size_t(12), size_t(17)}) {
        f.reset();
        f.setTranscript(joinWords(words, 0, at), true); drain(f);  // a pause
        CHECK_EQ(runs(f.formatted()).size(), at);                   // shown, but provisional
        f.setTranscript(text, true); drain(f);
        CHECK_EQ(f.finish(), once);
    }
}

// Leaving a list and starting one, however the words arrive.
static void listBreaks(const std::string &model) {
    LiveFormatter f(model, {}, cores(2));
    const std::pair<const char *, const char *> cases[] = {
        {"i have two points one the app is too slow two the text is too small i think we should start with the first one because it is easier", "\n\nI think"},
        {"my key points are one we need more testers two the design is not final apart from that everything is going well and i am happy with the team", "\n\nApart from"},
        {"first the steps one open the settings two click on install that is all you have to do and then you can start dictating", "\n\nThat is all"},
        {"there are three things to buy one milk two bread three eggs please also call the plumber when you get home", "\n\nPlease also"},
        {"there are three things to buy one milk two bread three eggs please also call the plumber when you get home", "\n2. Bread"},
    };
    for (const auto &[text, want] : cases)
        for (const auto &out : {whole(f, text), wordByWord(f, text)}) CHECK_MSG(out.find(want) != std::string::npos, out);
    const std::string twice = "i have two requests one please send me the slides two please invite omar to the call he has worked with this client before";
    const auto out = whole(f, twice);  // the item's own second sentence stays in it
    CHECK_MSG(out.find("\n\nHe") == std::string::npos, out);
    for (const char *text : {"one of the engineers said that the two systems are not compatible",
                             "it takes one or two days to arrive you can track it online"}) {
        const auto plain = whole(f, text);
        CHECK_MSG(plain.find("1.") == std::string::npos, plain);
    }
}

// Ordinary misheard words are put right, in whatever steps the words arrive;
// right ones, spoken list numbers, listed and taught words stay.
static void soundAlikes(const std::string &model) {
    LiveFormatter f(model, {}, cores(2));
    const std::pair<const char *, const char *> wrong[] = {
        {"please right the report and send it to the client before friday", "please write the report and send it to the client before friday"},
        {"we will meet at there office tomorrow morning to talk about it", "we will meet at their office tomorrow morning to talk about it"},
        {"i can here you very well now so please go on", "i can hear you very well now so please go on"},
    };
    for (const auto &[heard, want] : wrong) {
        CHECK_WORDS(want, whole(f, heard));
        const auto words = splitWords(heard);  // wordByWord() would insist on the heard words
        f.reset();
        for (size_t n = 1; n <= words.size(); ++n) { f.setTranscript(joinWords(words, 0, n), false); drain(f); }
        f.setTranscript(heard, true); drain(f);
        CHECK_WORDS(want, f.finish());
    }
    const std::string fine = "i can't see their house from here and there is no way to know whether you're right about it";
    std::vector<Choice> seen;
    f.setTrace([&](const Choice &c) { seen.push_back(c); }, true);
    CHECK_WORDS(fine, whole(f, fine));
    CHECK_WORDS(fine, wordByWord(f, fine));
    CHECK(!seen.empty());
    for (const auto &c : seen) {
        CHECK_MSG(!c.accepted, c.heard << " -> " << c.written);
        CHECK_MSG(c.heard != "can't" && c.heard != "no" && c.written != "no" && c.written != "not", c.heard << " -> " << c.written);
        if (!c.provisional) CHECK_EQ(splitWords(c.right).size(), size_t(4));
    }
    // The first word has nothing before it.
    for (const char *text : {"it's been on only two of the lists so far", "by quick marches through these mountains they came to the river"})
        CHECK_WORDS(text, whole(f, text));
    LiveFormatter taught(model, {"wright = right"}, cores(2));
    CHECK_WORDS("please right the report and send it to the client before friday",
                whole(taught, "please wright the report and send it to the client before friday"));
}

int main(int argc, char **argv) {
    const std::map<std::string, void (*)(const std::string &)> suites{
        {"invariant", invariant}, {"incremental", incremental}, {"revisions", revisions}, {"edges", edges},
        {"sessions", sessions}, {"corrected", corrected}, {"numbers", numbers}, {"listend", listEnd}, {"determinism", determinism}, {"long", longText}, {"listed", listed}, {"quality", quality}, {"commands", commands}, {"fulllist", fullList},
        {"random", randomWords}, {"context", context}, {"listbreaks", listBreaks}, {"soundalikes", soundAlikes}, {"heardlisted", heardListed}, {"unused", unusedEntries}, {"listitems", listItems}, {"listformat", listFormat}};
    const auto it = argc == 2 ? suites.find(argv[1]) : suites.end();
    if (it == suites.end()) { std::cerr << "usage: engine_model_test SUITE" << std::endl; return 2; }
    const auto model = requireModel();
    try { it->second(model); }
    catch (const std::exception &e) { CHECK_MSG(false, "exception: " << e.what()); }
    return finishTests();
}
