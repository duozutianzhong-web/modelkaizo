// An answer on its way. It belongs to the engine and not to the connection that asked for it: any number of listeners can follow it, from
// whatever moment on, and none of them holds up the writing or the others.
#pragma once
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "json.h"
#include "sealed.h"

namespace mk {

// How many tokens at the end are to go because they only repeat themselves; 0 unless they are too many for a line across a table or a program.
// The first is left: it was said, and only then went round. One of more than 8 has to stand there 6 times in a row, more often than a refrain.
// asked: how often the user wanted something said.
constexpr int kRepeated = 128;
int repeated(const std::vector<int>& tokens, int asked = 0);
constexpr int kNumber = -1;  // stands for the number a line begins with: a list that goes round counts on
bool numbers_line(const std::string& said, size_t at, std::string_view piece);  // piece, said at `at`, is one or goes on with it
int times_asked(const std::string& question);  // 「20回書いて」: 20; 0 if it speaks of no number of times
bool in_rows(const std::string& said);         // it ends in a program or a table, where equal lines may be right: they get kInRows tokens
constexpr int kInRows = 1024;
// Where a story begins to tell once more what it told before: its last whole lines, at least kSameLines of them, stand in the same order further up. npos if they do not.
size_t told_twice(const std::string& said);
size_t plan_before(const std::string& said);  // where the story begins behind the plan it was written by: scenes that are counted, and a word that no story says of itself. 0: there is none, or it may be the story
// Where a story begins behind a search that was written as text instead of being called: its name, its arguments, a word that it is done or left
// out. All of it if nothing else has come. 0: there is none, or it may be the story. Only for lines that are through, the last one if `over`.
size_t search_before(const std::string& said, bool over);
constexpr size_t kSameLines = 8, kSameBytes = 450;
// Where a text began to say the same few sentences in turns, however they are mixed: of its last 12 nearly all were said four times or more. Programs, tables
// and headings do not count. npos: it does not.
size_t goes_round(const std::string& said);
// Sentences that only say what will be done next: "Let me fix it and run the tests.", 「次に、テストを実行します。」. announces: the last one is such a sentence.
int announced(const std::string& said); bool announces(const std::string& said);
// A sentence that says what would still have to be written for the goal, though that could be done at once: 「目標に合わせるには、README.md に中継の説明を追加する必要があります。」. Empty: none. What costs money or is for the user to agree to is none.
// missed: also one that says that what was made does not reach the goal, 「目標は、Cloudflare Tunnelだけでは実現できません。」, by itself or under a heading that speaks of the goal.
std::string leaves_open(const std::string& said, bool missed = false);
// Told to go on (「進めろ」), the real Qwen4 gave its last answer once more, line by line, for three minutes. True once some lines of that stand there.
bool said_before(const std::string& said, const std::string& last);
size_t sentence_end(const std::string& said, size_t from);  // from, or where the sentence it stands in ends

// Thoughts that only go round, in however long a circle: nearly all of the last kRound tokens stand in groups of six that were there twice before.
class Rounds {
public:
    static constexpr int kRound = 256;
    bool push(int token);  // whether they do, now or earlier
private:
    std::vector<int> last_; std::unordered_map<uint64_t, int> seen_; std::deque<bool> old_; int olds_ = 0; bool round_ = false;
};

// The same for the text of a call. Changing a file, the real Qwen4 wrote the same lines for twelve minutes, and nobody saw it. A file may hold equal lines in good
// order: of 27,000 files of other people this would have stopped about 30, long ones that say the same of many things. Lines that are short count only by their tokens, and so do less than four that take turns: the 64 squares of a board are two of them.
class CallRounds {
public:
    bool push(int token, std::string_view piece, bool twice_is_right);  // the latter: an old and a new text stand in it (edit_file)
private:
    struct Window { size_t lines; int times, misses; std::deque<bool> l = {}; int bad = 0; };
    std::vector<int> tokens_; std::string line_; std::deque<std::string> last_; std::unordered_map<std::string, int> seen_; std::vector<Window> windows_{{60, 2, 1}, {40, 3, 1}, {24, 6, 1}}; bool round_ = false;
};

class Answer {
public:
    // Question number `at` of conversation `id` of `owner`; `added`: it was put there for this answer.
    Answer(const Owner& owner, std::string id, int at, bool added, Json options);
    Owner owner;        // his secret is wiped by the engine once the answer is over
    const std::string id; const int at; const bool added; const Json options;
    std::optional<bool> always;  // runs in the small PC were allowed for the whole conversation meanwhile, or not any more
    bool gone = false;  // the conversation has been deleted; this one, the one before and the next one are guarded by the engine
    std::string title;  // the conversation was given this one meanwhile
    bool more = false;  // the stopped reply goes on
    bool broken = false;  // the graphics card failed under it: what there is can go on without
    int pictures = 0;   // that came with the question
    std::vector<Json> replaced;  // the question that this one replaces, and what followed it

    void begin();                       // waiting is over
    void tell(const Json& event);
    void end(const Json& last);         // later events are ignored
    // Hands `send` everything that has happened and then what happens, in lines of an event stream, until the end or until `send`
    // returns false. When nothing happens for a while it gets a sign of life.
    void follow(const std::function<bool(const std::string&)>& send);
    static std::string line(const Json& event) { return "data: " + event.dump() + "\n\n"; }
    static constexpr int kQuiet = 15;   // seconds

private:
    struct Piece { std::string type, text; };  // of an answer: its type and all of its text so far; anything else: no type and the finished line
    void add(const Json& event);
    std::mutex m_; std::condition_variable changed_;
    std::vector<Piece> pieces_; std::string now_; bool passing_ = false; size_t count_ = 0;  // now_: how far it is, of which only the latest news counts
    double since_; bool over_ = false;
};

}  // namespace mk
