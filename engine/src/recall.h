// Finds passages of a conversation that have dropped out of the model's attention memory and bear on a new question.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "threadpool.h"
#include "tokenizer.h"

namespace mk {

// Calls f(hash, weight) for every term of a text: words for scripts that put spaces between them, otherwise pairs of characters.
void for_terms(const std::string& text, const std::function<void(uint64_t, float)>& f);

// The line above passages that are brought back.
inline constexpr const char* kExcerpts = "この会話のずっと前の部分からの抜粋(古い順)。次の発言に関係があれば使ってください。";

struct Passage { int64_t at, end; double score; std::string text; };  // tokens [at, end)

// Weighs the words that question and passage share by how rare they are in the conversation. gone: by 4 tokens, whether the model has
// lost them. Passages for which known() holds are left out. Returns at most `most` tokens' worth of them, oldest first.
std::vector<Passage> find_passages(const Tokenizer& tok, ThreadPool& pool, const std::vector<int>& tokens, const std::vector<char>& gone, const std::function<bool(int64_t, int64_t)>& known, const std::string& question, int most);

}  // namespace mk
