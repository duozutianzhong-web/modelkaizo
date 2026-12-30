// How a model marks who is speaking, how it thinks, and how it calls functions. Models are trained on one fixed layout
// each and answer badly in any other. The layout is recognised from the template that comes with the model.
#pragma once
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace mk {

class Tokenizer;
struct PackDir;

// A function the model may call. All arguments are texts, and all are needed.
struct Function { std::string name, what; std::vector<std::pair<std::string, std::string>> args; };

struct ChatFormat {
    // Pieces of a conversation: parts of the layout (true) and what people, pages or the model wrote (false).
    using Pieces = std::vector<std::pair<bool, std::string>>;
    enum Thinking { NEVER, SWITCH, LEVELS, ALWAYS };  // ALWAYS: it can be kept from it, but its answers are poor then
    enum System { NONE, FIRST, ANYWHERE };   // where messages of the system kind may stand
    enum Place { NOWHERE, ABOVE, BEFORE, AFTER, BELOW, AT_QUESTION, IN_QUESTION };  // of the list of functions: above what is told first, in the same message before or after it, below it, before the question, in it

    std::string begin;                       // once, at the very start. %e: the effort, %c: call_hint if there are functions
    System has_system = NONE;                // without it, such text goes in front of the question
    std::string system_a, system_b;          // what surrounds a system message
    std::string opening[2];                  // what the first one always says, without and with thinking; %e and %c as above
    int apart = 0;                           // it does so in a message of its own, before (1) or after (-1) what is told
    std::string system[2];                   // what is told if there is nothing else to tell
    std::string told_a, told_b;              // what surrounds the text in the first system message
    std::string closing[2];                  // what that message ends with, without and with functions; %e as above, %n: the name of the first one
    std::string user_a, user_b, reply_a, reply_b;
    std::string think_on, think_off;         // what a reply starts with
    std::string thought_a, thought_b;        // what surrounds a thought
    std::string heading;                     // ends the heading that every part of a reply has: a thought, the answer, a call. Empty: they have none
    std::string user_off;                    // appended to the question when thinking is off
    std::string lead;                        // the model itself starts a reply with this
    bool trim = false;                       // white space around a question is left out
    bool cut = false;                        // the model has seen each piece made into tokens by itself, an opening in one message excepted
    bool dated = false;                      // the beginning names today's date
    Thinking thinking = NEVER;
    std::vector<std::string> efforts;        // with LEVELS: what tells the model to think not at all, a little, much, very much
    std::vector<std::string> stops;          // besides the end-of-text tokens

    // Functions. %n stands for a name, %d for a description, %i for the number of a call, %p for the parameters as JSON,
    // %f for a whole function as JSON, %j the way programs usually wrap it, %r for the names of its arguments.
    Place list_at = NOWHERE;                 // NOWHERE: the model knows no functions
    std::string call_hint, list_a, item, arg, item_b, between, list_b;
    int indent = 0; const char *comma = ", ", *colon = ": "; char quote = '"';  // how that JSON is written
    std::string call_mark;                   // the token that begins a call; empty: the text itself tells
    std::string call_a, name_a, name_b, call_b;  // once per reply, before a name, between it and the arguments, after them
    std::string key_a, key_b, value_b;       // around each argument; empty: they form a JSON object
    std::string around_text;                 // if not empty: the arguments form an object with bare names, and this mark stands on both sides of every text
    std::string call_end;                    // of a reply that ends with a call
    bool call_alone = false;                 // a call stands in place of think_off
    std::string result_a, result_b;
    bool closed = false;                     // it is said that there are no arguments but these
    bool quoted = false;                     // the result is written as a JSON string
    bool goes_on = false;                    // the reply continues right behind the result
    int digits = 0;                          // of %i

    static ChatFormat detect(const std::string& architecture, const std::string& chat_template, const std::string& bos, const std::string& eos, bool add_bos);
    static ChatFormat of(const PackDir& d, const Tokenizer& t);

    // What a conversation begins with. told: what the model has to know, known: the functions it may call.
    Pieces open(int effort, const std::string& told = "", const std::vector<Function>& known = {}) const;
    bool daily() const { return dated || list_at == BELOW || (list_at == AFTER && apart <= 0) || (list_at >= AT_QUESTION && has_system != NONE); }  // the date in it is followed by more
    Pieces note(const std::string& s) const { return {{true, system_a}, {false, s}, {true, system_b}}; }
    // The first question adds what open() was given and could not say; later ones stand behind what is told then.
    Pieces question(const std::string& text, bool think, bool first, const std::string& told = "", const std::vector<Function>& known = {}) const;
    Pieces answer(bool think, bool after_result = false) const;  // invites a reply
    Pieces thoughts_begin() const { return {{true, think_on.empty() ? thought_a : ""}}; }  // behind answer(true), if the first thought is given to the model: with some it would begin it itself
    Pieces answered(const std::string& thought, const std::string& text, bool calls = false, bool after_result = false) const;  // a finished reply, except for its end
    std::string end(bool in_thought, bool calls) const;          // what a reply ends with that got this far
    // Ends a thought from outside, in the words Qwen recommends for a limit to thinking; the reply follows.
    Pieces enough() const { return {{false, "\n\nConsidering the limited time by the user, I have to give the solution based on the thinking directly now."}, {true, thought_b + (heading.empty() ? "" : reply_a + think_off)}}; }

    struct Call { std::string name, id; std::map<std::string, std::string> args; size_t end = 0; };  // end: where its arguments do, 0: they do not
    Pieces list(const std::vector<Function>& f) const;            // describes them to the model
    Pieces call(const std::string& name, int number, const std::string& key, const std::string& value) const;  // begins one; without a name the model chooses it, the value is left open
    Pieces call(const std::string& name, int number, const std::vector<std::pair<std::string, std::string>>& args) const;  // all of one, up to where complete() goes on
    std::vector<Call> calls(const std::string& said) const;
    // Whether the arguments are complete. What is left to write is then always the same.
    bool complete(const std::string& said, const std::vector<Function>& known, int number, std::string& rest) const;
    // The same, if its last argument is still being written: it is to end with `with`, a few plain words.
    bool ended(const std::string& said, const std::string& with, const std::vector<Function>& known, int number, std::string& rest) const;
    Pieces result(const std::string& text, const Call& c, int number) const;  // models that know no functions get it as if the user had brought it
};

// Tells the parts of a reply apart while it is being written.
class ReplyReader {
public:
    enum Part { THOUGHT, TEXT, CALL };
    struct Bit { Part part; bool mark; std::string s; };
    // calls: the functions the model may call now. begun: something of the first part has been written before.
    ReplyReader(const ChatFormat& f, Part first, const std::vector<Function>& calls, bool begun = false);
    // The next token: the text it shows and, if it is a mark, its name. Returns what is clear by now; what only separates the parts is left out.
    std::vector<Bit> push(const std::string& text, const std::string& mark);
    std::string held() { return std::move(held_); }  // at the end: text that could have become a call
    void answer() { part_ = TEXT; heading_ = false; skip_.clear(); }  // the thought was ended from outside
    void call() { part_ = CALL; said_ = true; heading_ = false; skip_.clear(); held_.clear(); }  // and so was the text: from here a call goes on that was begun for the model
    Part part() const { return part_; }
    bool within() const { return !heading_ && held_.empty(); }  // a part, not between two of them
    bool over() const { return over_; }              // the last token was the end of the reply
private:
    const ChatFormat& f_; Part part_; bool calls_, said_, heading_, last_ = true, over_ = false, at_line_ = true;
    std::string held_, open_, close_, after_, skip_; std::vector<std::string> starts_; std::vector<Bit> head_;
};

// Collects text into tokens. Control tokens are recognised only in the layout itself, never in what people wrote;
// neighbouring pieces of plain text are encoded together, as the model saw them in training, unless `cut`.
class ChatWriter {
public:
    explicit ChatWriter(const Tokenizer& t, bool cut = false) : t_(t), cut_(cut) {}
    void layout(std::string_view s);
    void add(const ChatFormat::Pieces& p, bool whole = false) { for (auto& [is_layout, s] : p) { is_layout ? layout(s) : text(s); if (cut_ && !whole) flush(); } }
    void text(std::string_view s);
    // Text may hold places of pictures, which become as many tokens as the picture has vectors.
    struct Picture { std::string file; int tokens = 0; };
    static std::string place_of(const Picture& p) { return kPlace + secret() + p.file + kPlace + std::to_string(p.tokens) + kPlace; }
    static constexpr char kPlace = 1;
    static const std::string& secret();  // differs in every run, so that no web page and no file can pretend to be a picture
    std::vector<Picture> pictures;     // in the order of their tokens
    void flush();
    std::string take_tail() { return std::move(plain_); }  // plain text at the end that has not been encoded
    std::vector<int> tokens;
private:
    const Tokenizer& t_; bool cut_; std::string plain_;
};

}  // namespace mk
