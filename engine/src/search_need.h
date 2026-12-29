// Whether a question can only be answered well with facts from the web. Left alone, models search far too seldom and make things up.
// Asked directly they know better: a few short questions are put behind the conversation, the answers compared, and all of it undone.
// In the same way: whether a question is about the user's own life. Only his notes can answer that, and it is not to go out. And whether he
// has asked for a change of his notes, see VaultTools::wish(). And whether a passage of a note, of which he said nothing, matters for the answer.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "chat_format.h"
#include "model.h"

namespace mk {

class SearchNeed {
public:
    enum What { FACTS, OWN_LIFE, ORDER, MATTERS };
    SearchNeed(Model& m, const ChatFormat& f, What what = FACTS);
    // Models answer such questions differently. Finds out on examples how this one does; the result is kept in `file`.
    // Where the weights come from the SSD this can take a quarter of an hour. As soon as `first` says that something else goes first it is put off;
    // the next call goes on from there, also after a new start.
    void learn(const std::string& file, const std::function<bool()>& first = {});
    bool put_off() const { return !known_ && put_off_; }  // until then the words of a question decide
    // `before`: tokens to read first, which are undone too. Very small models cannot tell; then the words of the question decide.
    // Of the own life only what the model says counts here: the words were looked at before, see Notes::where().
    // clear: a slight sign of it is not enough.
    bool operator()(State& s, const std::vector<int>& before, const std::string& question, bool clear = false) { return what_ != FACTS ? known_ && able_ && score(ask(s, before)) > (clear ? clear_ : 0) : !own_text(question) && (known_ && able_ ? score(ask(s, before)) > 0 : by_words(question)); }
    static std::string passage(const std::string& question, const std::string& text);  // what MATTERS is asked about
    bool alone(const std::string& question);  // the same in a conversation of its own, which has nothing else in it
    // How the end of what the person says sounds: 1 like a request to change something, -1 like a question, or a request to be told something,
    // 0 neither. It only leans on what the model says about an order, and never towards throwing a note away.
    static int sounds(const std::string& words);
    static int leans(const std::string& wish);  // the same for a whole VaultTools::wish(). Words in a note are only to be changed by that if the person names the note: it may be another one, or no note at all
    static bool own_text(const std::string& question);  // about a passage that stands in it: nothing to look up
    static bool by_words(const std::string& question);
    std::vector<float> ask(State& s, const std::vector<int>& before);  // for each question: how much rather yes than no
    // What ask() will read behind the conversation. Read along with its last tokens, see Model::forward_asking(), it costs a fraction; ask() takes the answers from there while `along` is set.
    struct Along { std::vector<std::vector<int>> asides; std::vector<float> answers; };
    void add_to(Along& a, const std::vector<int>& before) const;
    const Along* along = nullptr;
    double score(const std::vector<float>& a) const;                   // above 0: search
    bool known() const { return known_; }
    bool able() const { return known_ && able_; }  // it can tell

private:
    std::vector<int> aside(size_t i, const std::vector<int>& before) const;
    struct Probe { std::vector<int> tokens; int yes, no; };
    Model& m_; const ChatFormat& f_; What what_; std::vector<Probe> probes_; std::vector<double> weight_; double limit_ = 0, clear_ = 0, lean_ = 0; bool known_ = false, able_ = true, put_off_ = false; std::vector<std::vector<float>> seen_;  // seen_: what it said about the first examples, while it learns
};

}  // namespace mk
