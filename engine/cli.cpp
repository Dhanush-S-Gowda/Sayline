// Plain words in, formatted text out: one text per input line.
//     sayline-format MODEL.gguf [--words words.txt] [--live] [--threads N] [--beam N] [--rescore N]
// --live feeds the words one at a time, as dictation does.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include "live_formatter.h"

int main(int argc, char **argv) {
    using namespace sayline;
    if (argc < 2) { fprintf(stderr, "usage: sayline-format MODEL.gguf [--words FILE] [--live] [--threads N] [--beam N] [--rescore N]\n"); return 2; }
    std::vector<std::string> listed;
    bool live = false; int threads = 2; SearchOptions options;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--live") { live = true; continue; }
        if (i + 1 == argc) { fprintf(stderr, "%s needs a value\n", a.c_str()); return 2; }
        const std::string v = argv[++i];
        if (a == "--words") { std::ifstream f(v); listed = parseWordList({std::istreambuf_iterator<char>(f), {}}); }
        else if (a == "--threads") threads = std::stoi(v);
        else if (a == "--beam") options.beam = std::stoi(v);
        else if (a == "--rescore") options.rescore = std::stoi(v);
        else { fprintf(stderr, "unknown option %s\n", a.c_str()); return 2; }
    }
    try {
        LiveFormatter f(argv[1], listed, threads);
        f.options = options;
        for (std::string line; std::getline(std::cin, line);) {
            const auto t = std::chrono::steady_clock::now();
            f.reset();
            if (live) {
                const auto words = splitWords(line);
                for (size_t n = 1; n <= words.size(); ++n) { f.setTranscript(joinWords(words, 0, n), false); while (f.step()) {} }
            }
            f.setTranscript(line, true);
            while (f.step()) {}
            std::string out;
            for (char c : f.finish()) out += c == '\n' ? std::string("\\n") : std::string(1, c);
            std::cout << out << std::endl;
            fprintf(stderr, "%.2f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
        }
    } catch (const std::exception &e) { fprintf(stderr, "%s\n", e.what()); return 1; }
}
