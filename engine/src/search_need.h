// Whether a question can only be answered well with facts from the web. Left alone, models search far too seldom and make things up.
// Asked directly they know better: a few short questions are put behind the conversation, the answers compared, and all of it undone.
#pragma once
#include <string>
#include <vector>

#include "chat_format.h"
#include "model.h"

namespace mk {

class SearchNeed {
public:
    SearchNeed(Model& m, const ChatFormat& f);
    // Models answer such questions differently. Finds out on examples how this one does; the result is kept in `file`.
    // `work`: a prefix for temporary files.
    void learn(const std::string& file, const std::string& work);
    // `before`: tokens to read first, which are undone too. Very small models cannot tell; then the words of the question decide.
    // `answer`: what the model said to first(), if that has been read with the question already.
    bool operator()(State& s, const std::vector<int>& before, const std::string& question, const float* answer = nullptr) { return known_ && able_ ? score(ask(s, before, answer)) > 0 : by_words(question); }
    std::vector<int> first(const std::vector<int>& before) const;  // the first thing it asks; nothing if the words decide
    static bool by_words(const std::string& question);
    std::vector<float> ask(State& s, const std::vector<int>& before, const float* answer = nullptr);  // for each question: how much rather yes than no
    double score(const std::vector<float>& a) const;                   // above 0: search
    bool known() const { return known_; }

private:
    struct Probe { std::vector<int> tokens; int yes, no; };
    std::vector<int> tokens(const Probe& p, const std::vector<int>& before) const;
    bool asks(size_t i) const { return !known_ || weight_[i]; }
    Model& m_; const ChatFormat& f_; std::vector<Probe> probes_; std::vector<double> weight_; double limit_ = 0; bool known_ = false, able_ = true;
};

}  // namespace mk
