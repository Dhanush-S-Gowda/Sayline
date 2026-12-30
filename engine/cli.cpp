// Plain words in, formatted text out: one text per input line.
//     sayline-format MODEL.gguf [--words words.txt] [--live] [--threads N] [--beam N] [--rescore N]
// --live feeds the words one at a time, as dictation does.
// --trace prints JSON lines: every word decision, then {"type":"final",...} per input line.
// --all adds the sound-alike words that were left as heard.
// --stream (with --trace) takes a dictation as it grows: "+ text so far", "= text" after a
// pause, ". text" at the end; each input line is answered by one "text" or "final" line.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include "live_formatter.h"

static std::string quoted(const std::string &s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { out += '\\'; out += char(c); }
        else if (c < 0x20) { char buffer[8]; snprintf(buffer, sizeof buffer, "\\u%04x", c); out += buffer; }
        else out += char(c);
    }
    return out + "\"";
}
static void print(const sayline::Choice &c) {
    printf("{\"type\":\"fix\",\"at\":%zu,\"kind\":\"%s\",\"heard\":%s,\"written\":%s,\"left\":%s,\"right\":%s",
           c.at, c.kind, quoted(c.heard).c_str(), quoted(c.written).c_str(), quoted(c.left).c_str(), quoted(c.right).c_str());
    if (c.scored) printf(",\"heard_score\":%.3f,\"written_score\":%.3f,\"margin\":%.2f", c.heardScore, c.writtenScore, c.margin);
    printf(",\"accepted\":%s,\"provisional\":%s}\n", c.accepted ? "true" : "false", c.provisional ? "true" : "false");
    fflush(stdout);
}

int main(int argc, char **argv) {
    using namespace sayline;
    if (argc < 2) { fprintf(stderr, "usage: sayline-format MODEL.gguf [--words FILE] [--live] [--threads N] [--beam N] [--rescore N]\n"); return 2; }
    std::vector<std::string> listed;
    bool live = false, trace = false, all = false, stream = false; int threads = 2; double tau = 0.5, leave = 1e300, start = 1e300; int context = 0; SearchOptions options;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--live") { live = true; continue; }
        if (a == "--trace") { trace = true; continue; }
        if (a == "--all") { all = true; continue; }
        if (a == "--stream") { stream = trace = true; continue; }
        if (i + 1 == argc) { fprintf(stderr, "%s needs a value\n", a.c_str()); return 2; }
        const std::string v = argv[++i];
        if (a == "--words") { std::ifstream f(v); listed = parseWordList({std::istreambuf_iterator<char>(f), {}}); }
        else if (a == "--threads") threads = std::stoi(v);
        else if (a == "--tau") tau = std::stod(v);
        else if (a == "--list-leave") leave = std::stod(v);
        else if (a == "--list-start") start = std::stod(v);
        else if (a == "--list-context") context = std::stoi(v);
        else if (a == "--beam") options.beam = std::stoi(v);
        else if (a == "--rescore") options.rescore = std::stoi(v);
        else { fprintf(stderr, "unknown option %s\n", a.c_str()); return 2; }
    }
    try {
        LiveFormatter f(argv[1], listed, threads);
        f.options = options;
        f.tau = tau;
        if (leave < 1e300) f.listLeave = leave;
        if (start < 1e300) f.listStart = start;
        if (context) f.listContext = context;
        if (trace) f.setTrace(print, all);
        if (stream) {
            puts("{\"type\":\"ready\"}"); fflush(stdout);
            f.reset();
            for (std::string line; std::getline(std::cin, line);) {
                if (line.empty()) continue;
                const bool end = line[0] == '.';
                f.setTranscript(line.size() > 2 ? line.substr(2) : "", line[0] != '+');
                while (f.step()) {}
                if (end) printf("{\"type\":\"final\",\"formatted\":%s}\n", quoted(f.finish()).c_str());
                else printf("{\"type\":\"text\",\"formatted\":%s,\"pending\":%s}\n",
                            quoted(f.formatted()).c_str(), quoted(f.pending()).c_str());
                fflush(stdout);
                if (end) f.reset();
            }
            return 0;
        }
        for (std::string line; std::getline(std::cin, line);) {
            const auto t = std::chrono::steady_clock::now();
            f.reset();
            if (live) {
                const auto words = splitWords(line);
                for (size_t n = 1; n <= words.size(); ++n) { f.setTranscript(joinWords(words, 0, n), false); while (f.step()) {} }
            }
            f.setTranscript(line, true);
            while (f.step()) {}
            if (trace) {
                printf("{\"type\":\"final\",\"formatted\":%s}\n", quoted(f.finish()).c_str()); fflush(stdout);
                continue;
            }
            std::string out;
            for (char c : f.finish()) out += c == '\n' ? std::string("\\n") : std::string(1, c);
            std::cout << out << std::endl;
            fprintf(stderr, "%.2f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
        }
    } catch (const std::exception &e) { fprintf(stderr, "%s\n", e.what()); return 1; }
}
