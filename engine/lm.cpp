#include "lm.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include "llama.h"

namespace sayline {
namespace {
constexpr int kContext = 3072;  // cache cells for both slots and all rows
constexpr int kTailRows = 64;   // next-token distributions kept per slot

// e^x for x <= 0, accurate to about 1e-6, in a form compilers vectorise.
inline float expNegative(float x) {
    x = x < -87.0f ? -87.0f : x;
    const float n = float(int(x * 1.44269504f - 0.5f));
    const float r = x - n * 0.693145752f - n * 1.42860677e-6f;
    const float p = 1.0f + r * (1.0f + r * (0.5f + r * (0.166666672f + r * (0.0416664891f + r * (0.00833336077f + r * 0.00139304355f)))));
    const int bits = (int(n) + 127) << 23;
    float scale;
    std::memcpy(&scale, &bits, sizeof scale);
    return p * scale;
}
// log of the sum of e^logit, which turns logits into log-probabilities.
float logSum(const float *logits, int n) {
    constexpr int kLanes = 16;
    float top[kLanes], sum[kLanes] = {};
    std::fill(top, top + kLanes, -1e30f);
    int i = 0;
    for (; i + kLanes <= n; i += kLanes)
        for (int k = 0; k < kLanes; ++k) top[k] = top[k] > logits[i + k] ? top[k] : logits[i + k];
    float most = *std::max_element(top, top + kLanes);
    for (int j = i; j < n; ++j) most = std::max(most, logits[j]);
    for (i = 0; i + kLanes <= n; i += kLanes)
        for (int k = 0; k < kLanes; ++k) sum[k] += expNegative(logits[i + k] - most);
    double total = 0;
    for (float v : sum) total += v;
    for (; i < n; ++i) total += expNegative(logits[i] - most);
    return most + float(std::log(total));
}
}  // namespace

Lm::Lm(const std::string &gguf, int threads) {
    static std::once_flag once;
    std::call_once(once, [] {
        llama_log_set([](ggml_log_level level, const char *text, void *) {
            if (level == GGML_LOG_LEVEL_ERROR) fputs(text, stderr);
        }, nullptr);
        llama_backend_init();
    });
    auto mp = llama_model_default_params();
    m_model = llama_model_load_from_file(gguf.c_str(), mp);
    if (!m_model) throw std::runtime_error("Cannot load the language model: " + gguf);
    auto cp = llama_context_default_params();
    cp.n_ctx = kContext;
    cp.n_batch = kContext;
    cp.n_ubatch = 512;
    cp.n_seq_max = kSlots + kRows;
    cp.n_threads = cp.n_threads_batch = threads;
    cp.kv_unified = true;  // rows share the slot's cells
    cp.no_perf = true;
    m_ctx = llama_init_from_model(m_model, cp);
    if (!m_ctx) { llama_model_free(m_model); throw std::runtime_error("Cannot start the language model."); }
    m_vocab = llama_model_get_vocab(m_model);
    m_vocabSize = llama_vocab_n_tokens(m_vocab);
    // Every text starts with the start token, so its first real token gets a
    // proper probability too. Models without one use their end token.
    m_startId = llama_vocab_bos(m_vocab);
    if (m_startId < 0) m_startId = llama_vocab_eos(m_vocab);
    m_endText = llama_vocab_get_text(m_vocab, llama_vocab_eos(m_vocab));
    m_slots.resize(kSlots);
    for (int i = kSlots + kRows - 1; i >= kSlots; --i) m_freeSeqs.push_back(i);
}
Lm::~Lm() {
    if (m_ctx) llama_free(m_ctx);
    if (m_model) llama_model_free(m_model);
}
Tokens Lm::encode(const std::string &text) const {
    if (text.empty()) return {};
    std::vector<llama_token> out(text.size() + 8);
    int n = llama_tokenize(m_vocab, text.data(), int(text.size()), out.data(), int(out.size()), false, true);
    if (n < 0) { out.resize(-n); n = llama_tokenize(m_vocab, text.data(), int(text.size()), out.data(), int(out.size()), false, true); }
    return Tokens(out.begin(), out.begin() + std::max(n, 0));
}
std::string Lm::piece(int token) const {
    std::string s(64, '\0');
    int n = llama_token_to_piece(m_vocab, token, s.data(), int(s.size()), 0, true);
    if (n < 0) { s.resize(-n); n = llama_token_to_piece(m_vocab, token, s.data(), int(s.size()), 0, true); }
    s.resize(std::max(n, 0));
    return s;
}
bool Lm::isSpecial(int token) const {
    return llama_vocab_get_attr(m_vocab, token) & (LLAMA_TOKEN_ATTR_CONTROL | LLAMA_TOKEN_ATTR_UNKNOWN);
}
int Lm::takeSeq() {
    if (m_freeSeqs.empty()) throw std::runtime_error("Too many candidate rows.");
    const int s = m_freeSeqs.back();
    m_freeSeqs.pop_back();
    return s;
}
void Lm::decode(const std::vector<Item> &items) {
    const int n = int(items.size());
    std::vector<llama_token> tokens(n);
    std::vector<llama_pos> pos(n);
    std::vector<int32_t> counts(n, 1);
    std::vector<llama_seq_id> seqs(n);
    std::vector<llama_seq_id *> seqPtrs(n + 1, nullptr);
    std::vector<int8_t> outs(n);
    for (int i = 0; i < n; ++i) {
        tokens[i] = items[i].token; pos[i] = items[i].pos;
        seqs[i] = items[i].seq; seqPtrs[i] = &seqs[i]; outs[i] = items[i].out;
    }
    llama_batch batch{};
    batch.n_tokens = n; batch.token = tokens.data(); batch.pos = pos.data();
    batch.n_seq_id = counts.data(); batch.seq_id = seqPtrs.data(); batch.logits = outs.data();
    m_tokensRun += size_t(n);
    if (llama_decode(m_ctx, batch) != 0) throw std::runtime_error("The language model could not process the text.");
}
Dist Lm::distribution(int item) const {
    const float *logits = llama_get_logits_ith(m_ctx, item);
    const float norm = logSum(logits, m_vocabSize);
    Dist out(logits, logits + m_vocabSize);
    for (float &v : out) v -= norm;
    return out;
}
double Lm::logprob(int item, int token) const {
    const float *logits = llama_get_logits_ith(m_ctx, item);
    return logits[token] - logSum(logits, m_vocabSize);
}

const Lm::Context &Lm::context(int slot, const std::string &text) {
    auto &c = m_slots[slot];
    const auto full = c.preamble + text;
    Tokens ids{m_startId};
    const auto body = encode(full);
    ids.insert(ids.end(), body.begin(), body.end());
    const int size = int(ids.size()), old = int(c.ids.size());
    int same = 0;
    while (same < std::min(size, old) && ids[same] == c.ids[same]) ++same;
    auto *memory = llama_get_memory(m_ctx);
    c.text = full;
    c.computed = 0;

    // The same text, or a prefix of it whose distribution is still known: free.
    if (same == size && c.distAfter(size)) {
        if (size < old) {
            llama_memory_seq_rm(memory, slot, size, -1);
            c.ids = std::move(ids);
            c.tokenLps.resize(size - 1);
            c.tail.resize(size - c.tailFrom + 1);
        }
        return c;
    }
    int keep;
    if (old && same == old) {  // pure extension: the old distributions stay valid
        keep = same;
        c.tokenLps.push_back(c.next()[ids[same]]);
    } else {  // re-run from one token before the first difference
        keep = std::max(std::min(same, size) - 1, 0);
        llama_memory_seq_rm(memory, slot, keep, -1);
        c.tokenLps.resize(keep);
        c.tail.clear();
        c.tailFrom = keep + 1;
    }
    std::vector<Item> items;
    for (int i = keep; i < size; ++i) items.push_back({ids[i], i, slot, true});
    try { decode(items); } catch (...) {
        llama_memory_seq_rm(memory, slot, -1, -1);
        const auto preamble = c.preamble;
        c = {}; c.preamble = preamble;
        throw;
    }
    for (int i = 0; i < size - keep; ++i) {
        c.tail.push_back(distribution(i));
        if (keep + i + 1 < size) c.tokenLps.push_back(c.tail.back()[ids[keep + i + 1]]);
    }
    if (const int extra = int(c.tail.size()) - kTailRows; extra > 0) {
        c.tail.erase(c.tail.begin(), c.tail.begin() + extra);
        c.tailFrom += extra;
    }
    c.ids = std::move(ids);
    c.computed = size - keep;
    return c;
}

std::vector<Lm::Row> Lm::step(int slot, std::vector<Row> rows, const std::vector<int> &parents, const Tokens &tokens) {
    auto *memory = llama_get_memory(m_ctx);
    const int base = int(m_slots[slot].ids.size());
    std::vector<Row> out;
    std::vector<Item> items;
    for (size_t i = 0; i < tokens.size(); ++i) {
        // An empty `rows` means the slot itself is the only parent.
        const int from = rows.empty() ? slot : rows[parents[i]].seq;
        const int length = rows.empty() ? 0 : rows[parents[i]].length;
        const int seq = takeSeq();
        llama_memory_seq_cp(memory, from, seq, -1, -1);
        out.push_back({seq, length + 1, {}});
        items.push_back({tokens[i], base + length, seq, true});
    }
    decode(items);
    for (size_t i = 0; i < out.size(); ++i) out[i].next = distribution(int(i));
    release(rows);
    return out;
}
void Lm::release(std::vector<Row> &rows) {
    for (auto &r : rows) {
        llama_memory_seq_rm(llama_get_memory(m_ctx), r.seq, -1, -1);
        m_freeSeqs.push_back(r.seq);
    }
    rows.clear();
}
std::vector<std::vector<double>> Lm::extend(int slot, const std::vector<Tokens> &feeds, int upto) {
    auto *memory = llama_get_memory(m_ctx);
    const auto &c = m_slots[slot];
    const int base = upto < 0 ? int(c.ids.size()) : upto;
    const Dist *first = c.distAfter(base);
    std::vector<std::vector<double>> result(feeds.size());
    size_t room = kContext;  // cells the slots leave free
    for (const auto &s : m_slots) room -= std::min(room, s.ids.size());
    for (size_t start = 0, end; start < feeds.size(); start = end) {
        size_t cells = 0;
        for (end = start; end < feeds.size() && end < start + size_t(kRows); ++end) {
            cells += feeds[end].size();
            if (end > start && cells > room) break;
        }
        std::vector<Row> rows;
        std::vector<Item> items;
        for (size_t i = start; i < end; ++i) {
            const auto &f = feeds[i];
            result[i].push_back(first ? (*first)[f[0]] : 0.0);
            if (f.size() < 2) continue;
            const int seq = takeSeq();
            llama_memory_seq_cp(memory, slot, seq, 0, base);
            rows.push_back({seq, 0, {}});
            for (size_t k = 0; k + 1 < f.size(); ++k) items.push_back({f[k], base + int(k), seq, true});
        }
        if (!items.empty()) decode(items);
        int d = 0;
        for (size_t i = start; i < end; ++i)
            for (size_t k = 1; k < feeds[i].size(); ++k) result[i].push_back(logprob(d++, feeds[i][k]));
        release(rows);
    }
    return result;
}
double Lm::resplit(int slot, const Tokens &full) {
    const auto &c = m_slots[slot];
    size_t same = 0;
    while (same < std::min(c.ids.size(), full.size()) && c.ids[same] == full[same]) ++same;
    const int keep = int(same) - 1;
    const auto lps = extend(slot, {Tokens(full.begin() + keep, full.end())}, keep)[0];
    // The first value belongs to a token both splits share.
    return std::accumulate(lps.begin() + 1, lps.end(), 0.0)
         - std::accumulate(c.tokenLps.begin() + keep, c.tokenLps.end(), 0.0);
}
std::vector<double> Lm::continuations(int slot, const std::vector<std::string> &texts) {
    const auto &c = m_slots[slot];
    std::vector<double> out(texts.size());
    std::vector<Tokens> feeds;
    std::vector<size_t> owner;
    for (size_t i = 0; i < texts.size(); ++i) {
        Tokens full{m_startId};
        const auto body = encode(c.text + texts[i]);
        full.insert(full.end(), body.begin(), body.end());
        if (full.size() > c.ids.size() && std::equal(c.ids.begin(), c.ids.end(), full.begin())) {
            feeds.emplace_back(full.begin() + long(c.ids.size()), full.end());
            owner.push_back(i);
        } else out[i] = resplit(slot, full);
    }
    const auto lps = extend(slot, feeds);
    for (size_t k = 0; k < feeds.size(); ++k) out[owner[k]] = std::accumulate(lps[k].begin(), lps[k].end(), 0.0);
    return out;
}
}  // namespace sayline
