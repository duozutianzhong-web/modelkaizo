// How a model marks who is speaking. Models are trained on one fixed layout each and answer badly in any other.
// The layout is recognised from the template that comes with the model.
#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace mk {

class Tokenizer;
struct PackDir;

struct ChatFormat {
    enum Thinking { NEVER, SWITCH, LEVELS };
    std::string begin;                       // once, at the very start
    std::string begin_think;                 // instead of `begin` when thinking
    std::string system_think;                // instead of `system` when thinking
    std::string system, system_a, system_b;  // what the model expects to be told first, and what surrounds such a message
    std::string user_a, user_b, reply_a, reply_b;
    std::string think_on, think_off;         // what a reply starts with
    std::string think_end = "</think>", after_think = "\n\n";  // one token that ends the thoughts, and what stands between it and the answer
    // Some models write a reply in several parts, each with a head that ends with this token. Parts whose head contains thought_head are thoughts.
    std::string head_end, thought_head;
    std::string user_off;                    // appended to the question when thinking is off
    std::string lead;                        // the model itself starts a reply with this
    bool system_in_user = false;             // no messages of the system kind: such text goes in front of the question
    bool trim = false;
    Thinking thinking = NEVER;
    std::vector<std::string> efforts;        // with LEVELS: what tells the model to think not at all, a little, much, very much
    bool effort_alone = false;               // and whether that is a message of its own
    std::vector<std::string> stops;          // besides the end-of-text tokens
    std::string tool_a, tool_b;              // what surrounds the result of a function the model called; empty if it cannot call any

    static ChatFormat detect(const std::string& architecture, const std::string& chat_template, const std::string& bos, const std::string& eos, bool add_bos);
    static ChatFormat of(const PackDir& d, const Tokenizer& t);

    // Pieces of a conversation: parts of the layout (true) and what people or the model wrote (false).
    using Pieces = std::vector<std::pair<bool, std::string>>;
    Pieces open(bool think) const;                               // before the first question
    Pieces note(const std::string& text) const;                  // tells the model something between questions; not with system_in_user
    Pieces question(const std::string& text, bool think, bool first) const;
    Pieces answer(bool think) const;                             // invites a reply
    // Of a search. Models that know no functions get it as if the user had brought it.
    Pieces result(const std::string& text) const { return tool_a.empty() ? question(text, true, false) : Pieces{{true, tool_a}, {false, text}, {true, tool_b}}; }
    Pieces answered(const std::string& thought, const std::string& text) const;  // a finished reply, except for its end
    // Ends a thought from outside, in the words Qwen recommends for a limit to thinking; the reply follows.
    Pieces enough() const { return {{false, std::string("\n\nConsidering the limited time by the user, I have to give the solution based on the thinking directly now.") + (after_think == "\n\n" ? "\n" : "")}, {true, think_end + after_think}}; }
    static Pieces called(const std::string& call);               // how the model called a function; follows answered()
    std::string system_text(bool think) const;
};

// Collects text into tokens. Control tokens are recognised only in the layout itself, never in what people wrote;
// neighbouring pieces of plain text are encoded together, as the model saw them in training.
class ChatWriter {
public:
    explicit ChatWriter(const Tokenizer& t) : t_(t) {}
    void layout(std::string_view s);
    void add(const ChatFormat::Pieces& p) { for (auto& [is_layout, s] : p) is_layout ? layout(s) : text(s); }
    void text(std::string_view s);
    // Text may hold places of pictures, which become as many tokens as the picture has vectors.
    struct Picture { std::string file; int tokens = 0; };
    static std::string place_of(const Picture& p) { return kPlace + p.file + kPlace + std::to_string(p.tokens) + kPlace; }
    static constexpr char kPlace = 1;  // must not occur in text otherwise
    std::vector<Picture> pictures;     // in the order of their tokens
    void flush();
    std::string take_tail() { return std::move(plain_); }  // plain text at the end that has not been encoded
    std::vector<int> tokens;
private:
    const Tokenizer& t_; std::string plain_;
};

}  // namespace mk
