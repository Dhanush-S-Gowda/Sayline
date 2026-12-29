// Minimal assertions for the engine tests: no Qt, so they build wherever the engine does.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

inline int g_failures = 0;
inline int g_checks = 0;

inline std::ostream &operator<<(std::ostream &o, const std::vector<std::string> &v) {
    o << "[";
    for (size_t i = 0; i < v.size(); ++i) o << (i ? ", " : "") << '"' << v[i] << '"';
    return o << "]";
}
#define CHECK_MSG(cond, msg) do { ++g_checks; if (!(cond)) { ++g_failures; \
    std::cerr << __FILE__ << ":" << __LINE__ << ": FAIL " << msg << std::endl; } } while (0)
#define CHECK(cond) CHECK_MSG(cond, #cond)
#define CHECK_EQ(got, want) do { const auto g_ = (got); const decltype(g_) w_ = (want); \
    CHECK_MSG(g_ == w_, #got << "\n    got:      " << g_ << "\n    expected: " << w_); } while (0)

inline int finishTests() {
    std::cerr << (g_checks - g_failures) << "/" << g_checks << " checks passed" << std::endl;
    // A run that checked nothing is a broken test, not a success.
    return g_failures || !g_checks ? 1 : 0;
}

// The model is required: CI sets SAYLINE_REQUIRE_ALL=1, which turns the skip into a failure.
inline std::string requireModel() {
    const char *path = std::getenv("SAYLINE_LM");
    FILE *f = path && *path ? std::fopen(path, "rb") : nullptr;
    if (f) { std::fclose(f); return path; }
    const char *all = std::getenv("SAYLINE_REQUIRE_ALL");
    const bool required = all && std::strcmp(all, "1") == 0;
    std::cerr << (required ? "FAIL" : "SKIP") << ": set SAYLINE_LM to the SmolLM2-135M GGUF file (got \""
              << (path ? path : "") << "\")" << std::endl;
    std::exit(required ? 1 : 77);
}
