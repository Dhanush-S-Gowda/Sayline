#pragma once
// A small causal language model (GGUF, llama.cpp) that scores text.
//
// The text before the point being decided is a "slot": it stays in the KV cache
// between calls, so a new call runs only the tokens that changed. Candidates
// are rows that share a slot's cache cells; the text is never copied per row.
#include <memory>
#include <string>
#include <utility>
#include <vector>

struct llama_model;
struct llama_context;
struct llama_vocab;

namespace sayline {

using Tokens = std::vector<int>;
using Dist = std::vector<float>;  // log P(next token) over the vocabulary

class Lm {
public:
    static constexpr int kSlots = 2;     // 0: formatter, 1: word check
    static constexpr int kRows = 32;     // rows alive at once

    // Everything before the gap in one slot.
    struct Context {
        std::string text;                // preamble included
        Tokens ids;                      // start token first
        std::vector<double> tokenLps;    // [i] = log P(ids[i+1] | ids[..i])
        std::vector<Dist> tail;          // [r] = log P(next | first tailFrom + r ids)
        int tailFrom = 0;
        int computed = 0;                // tokens run by the call that made it
        std::string preamble;
        const Dist &next() const { return tail.back(); }
        const Dist *distAfter(int n) const {
            const int r = n - tailFrom;
            return r >= 0 && r < int(tail.size()) ? &tail[r] : nullptr;
        }
    };
    struct Row { int seq; int length; Dist next; };  // one branch of a slot

    // Throws std::runtime_error if the model cannot be loaded.
    Lm(const std::string &gguf, int threads);
    ~Lm();
    Lm(const Lm &) = delete;
    Lm &operator=(const Lm &) = delete;

    size_t tokensRun() const { return m_tokensRun; }  // the work done so far
    Tokens encode(const std::string &text) const;
    std::string piece(int token) const;
    int vocabSize() const { return m_vocabSize; }
    bool isSpecial(int token) const;
    const std::string &endText() const { return m_endText; }
    int startId() const { return m_startId; }

    void setPreamble(int slot, const std::string &text) { m_slots[slot].preamble = text; }
    const Context &context(int slot, const std::string &text);

    // Row i of the result is rows[parents[i]] plus tokens[i]. The old rows are freed.
    std::vector<Row> step(int slot, std::vector<Row> rows, const std::vector<int> &parents, const Tokens &tokens);
    void release(std::vector<Row> &rows);

    // log P of each token of feeds[i] after the slot's text (or its first `upto` tokens).
    std::vector<std::vector<double>> extend(int slot, const std::vector<Tokens> &feeds, int upto = -1);
    // log P(text | slot), with the tokenizer's real split of the joined string.
    std::vector<double> continuations(int slot, const std::vector<std::string> &texts);
    // The same for one text whose join changes how the end of the slot is split.
    double resplit(int slot, const Tokens &full);

private:
    struct Item { int token, pos, seq; bool out; };
    void decode(const std::vector<Item> &items);
    Dist distribution(int item) const;           // after the last decode
    double logprob(int item, int token) const;
    int takeSeq();
    std::string m_endText;
    size_t m_tokensRun = 0;
    int m_startId = 0, m_vocabSize = 0;
    std::vector<int> m_freeSeqs;
    std::vector<Context> m_slots;
    llama_model *m_model = nullptr;
    llama_context *m_ctx = nullptr;
    const llama_vocab *m_vocab = nullptr;
};

}  // namespace sayline
