// Conversations: turns messages into tokens, generates replies, and keeps everything on disk so nothing is read twice.
// Questions are answered one after the other on a thread of their own, whether or not anybody is listening.
// They belong to people, each of whom has a secret. It comes with everything he asks for, is kept only while his question is answered,
// and is never written down. What is somebody else's does not exist for him.
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <vector>

#include "activity.h"
#include "answer.h"
#include "chat_format.h"
#include "decode.h"
#include "json.h"
#include "model.h"
#include "search_need.h"
#include "turn_log.h"
#include "web_search.h"
#include "vision.h"

namespace mk {

class ChatEngine {
public:
    static const std::vector<Function> kFunctions; static const char* const kUse;  // what the model can do to search the web, and when it is to
    ChatEngine(Model& m, const std::string& dir, WebSearch web = WebSearch(), std::unique_ptr<Vision> eyes = nullptr);

    Json list(const Secret& who) const;
    Json read(const Secret& who, const std::string& id) const { return read(room(who, id)); }
    // The conversations that contain all of the words: [{id}], and if one is in a message {at: its number, before, hit, after}.
    Json search(const Secret& who, const std::string& words) const;
    void remove(const Secret& who, const std::string& id);
    void rename(const Secret& who, const std::string& id, const std::string& title);
    // What he wants the model to keep to in every conversation.
    std::string rules(const Secret& who) const;
    void set_rules(const Secret& who, const std::string& text);
    // Files that come with questions. add_file: {name, size, text, pages}, or for a picture {name, size, kind: "image", width, height, rgb, view},
    // rgb: its pixels in base64, view: a small JPEG as data URL; returns {id, name, kind, size, tokens} and pages or width and height. A file
    // nobody asks anything about is removed after two days. file: the text, or the view, of one that belongs to conversation `chat`.
    Json add_file(const Secret& who, const Json& request);
    void remove_file(const Secret& who, const std::string& id);
    std::string file(const Secret& who, const std::string& chat, const std::string& id) const { return file(room(who, chat), id); }
    // Puts a question where its turn will come. chat: the conversation; none, or an unknown one with `new`, begins one. text: the question,
    // files: [id] that come with it; with `again` they replace the last question, or without both that
    // one is answered anew. more: the reply to it, which was stopped and says {more: true}, goes on. key: a request with the same key as the
    // last one is that request, sent once more because the reply was lost; then the result is what live() returns.
    std::shared_ptr<Answer> ask(const Secret& who, const Json& request);
    std::shared_ptr<Answer> live(const Secret& who, const std::string& id) const;  // what is being written or waits in this conversation, if anything
    void hurry(const Secret& who, const std::string& id);  // enough thought: the reply is to begin
    void stop(const Secret& who, const std::string& id);  // the answer in this conversation; a question that still waits is withdrawn. No id: what is being written for him.
    void work();                       // answers what is asked, until end() is called
    void end() { std::lock_guard<std::mutex> l(queue_); end_ = true; more_.notify_all(); }  // work() returns when nothing waits any more
    Json status() const;                   // for anybody: whether it is busy
    Json status(const Secret& who) const;  // and which of his conversations are answered or wait
    // Conversations from before they were encrypted lie in the folder itself and belong to nobody. adopt() makes all of them his, one after
    // the other, with the rules and files next to them, and returns how many. What was plain is removed only after the encrypted form has been
    // read back and compared; whenever it is stopped, all of it is there in one form or the other. What fails stays where it is, and one whose name he has given to another gets a new one.
    int adopt(const Secret& who);
    int plain() const;                     // how many there are
    // The way back: all of his conversations with their files, and his rules, as they were before they were encrypted, in `to`, which is new or
    // empty. What lies in `dir` is only read; another program may be using it.
    struct Copied { int chats = 0; std::vector<std::string> unread; };
    static Copied copy_plain(const std::string& dir, const Secret& who, const std::string& to);
    const Activity& activity() const { return doing_; }
    struct Call : ChatFormat::Call { std::string goal, page; std::vector<std::string> queries; };
    static std::vector<Call> calls(const ChatFormat& f, const std::string& said);  // what the model asks for
    // Leaves only words that the model has made: nothing that contains one of the texts the user has written, or a long piece of one, nor
    // `begun` alone, the date which a search is made to begin with. A text of one word may be part of more: without it nothing can be found.
    static void own_words(std::vector<Call>& c, const std::vector<std::string>& written, const std::string& begun, const std::vector<std::string>& of_files = {});  // of_files: numbers and addresses in them

private:
    using Emit = std::function<void(const Json&)>;
    struct Room { std::string dir; Vault vault; };  // where a conversation lies, and what opens it
    std::string home(const Owner& who) const { return dir_ + "/" + who.id; }
    Room room(const Owner& who, const std::string& id) const;
    Room lobby(const Owner& who) const { return {home(who), Vault(who.secret, "")}; }  // what is his but in no conversation: rules, and files no question has taken along yet
    static std::string file_path(const Room& r, const std::string& id);
    std::string file(const Room& r, const std::string& id) const;
    std::string words(const Room& r, const Json& question) const;  // what the model reads of it
    bool can_see(const Room& r, const Json& file) const;
    ChatWriter::Picture place(const Json& file) const;  // of a picture that can be seen
    Json read(const Room& r) const;
    std::string read_text(const Room& r) const;  // chat.json as it is
    std::string create(const Owner& who, std::string id);
    void discard(const std::string& path) const;
    void adopt(const Owner& who, const std::string& id);
    void settle(const std::string& home) const;  // finishes what a stop of adopt() has left; whoever holds queue_, or is alone
    std::shared_ptr<Answer> find(const Owner& who, const std::string& id) const;
    void line_up() const;                                // tells the questions that wait how many are before them
    void prepare();                                      // reads ahead of time what conversations with web search begin with
    Json answer(Answer& a);                              // returns the last event
    bool keep(const Answer& a, Json& chat) const;        // false: the conversation has been deleted meanwhile
    void close() { st_.reset(); open_ = {}; unseen_.clear(); sights_.clear(); }
    // What lies on disk of a conversation, in its own folder: chat.json (the text), tokens (exactly what the model has read and
    // written), and state-N with the memory files: what the model remembered after N tokens. The states only save time: the rest
    // of the tokens, or all of them, can be read again. The first two are always complete, whenever the program is stopped.
    static std::vector<int64_t> saved(const std::string& path);  // the N of its states, longest first; what a stop left unfinished is removed
    static void forget(const std::string& path);                 // all states
    bool known(const std::vector<int>& tokens) const;  // whether the model has them all
    void convert(const Room& r, const Json& messages);
    void open(const Room& r, const Json& messages);
    void store();
    bool reopen(bool in_thought);  // takes back the end of the last reply; false: nothing would be left to run
    void render(ChatWriter& w, const Room& r, const Json& messages, size_t from, bool think, const std::string& told = "", const std::vector<Function>& known = {}) const;  // told, known: what goes with the first question
    std::string recall(const std::string& text, Json& shown);
    ChatFormat::Call first_call(const std::string& said) const;
    // Does what the model asked for and returns what it gets to read. Found pages are added to `sources`.
    std::string look_up(std::vector<Call> c, const std::string& question, const Json& msgs, const Json& steps, Json& sources, bool insists, const std::vector<std::string>& of_files, const Emit& emit);  // insists: it has been told that it searched for this before
    void learn_need();
    void run(const std::vector<int>& t, float* logits, const Emit& emit);
    // What every new conversation with web search begins with, up to the date. It is read once and then kept on disk.
    std::vector<int> beginning(int effort, const std::string& rules) const;
    std::string opening(const std::tm& day) const;
    // Puts the empty conversation behind `known`, which must have been taken from beginning(). kept: where it lies; without rules in it, it is nobody's.
    void begin(const std::vector<int>& known, const Room& kept);
    void write_file(const Room& r, const std::string& name, const std::string& data) const;

    Model& m_;
    Activity doing_;
    std::string dir_;
    mutable std::mutex queue_, files_, adopting_;  // files_: held for a moment while chat.json is read or replaced
    std::condition_variable more_, stored_; bool end_ = false;
    std::shared_ptr<Answer> now_;       // this and the next two are guarded by queue_
    std::deque<std::shared_ptr<Answer>> waiting_;
    bool preparing_ = true, storing_ = false;
    std::atomic<bool> stop_{false}, hurry_{false};
    // The conversation in memory. It belongs to the working thread as long as that is preparing, answering or storing, then to who holds queue_.
    Room open_;
    std::unique_ptr<State> st_;
    std::vector<int> pending_;  // tokens that belong to the conversation but have not been run yet
    TurnLog log_;
    int64_t logged_ = 0, before_ = 0, kept_ = 0;  // in tokens: the length in log_, where its latest turn begins, and up to where nothing has to be read again
    int64_t chosen_ = 0; int unread_ = 0;         // State::choices() of the latest saved state; the last tokens in log_, which are read together with the next question
    int effort_ = -1;
    int told_ = 0;              // the day on which the model was told how to search the web; 0: not at all
    int rules_ = 0, rules_at_ = 0;  // which rules it was told, and at which token; 0: none
    WebSearch web_;
    std::unique_ptr<SearchNeed> need_;
    double reading_ = 60;       // tokens read per second
    double seeing_ = 0;         // seconds that the pictures took in the latest run()
    struct Reminder { int from, to, at; };  // tokens [from, to) were repeated at `at`
    std::vector<Reminder> reminders_;
    std::unique_ptr<Vision> eyes_;                  // turns pictures into what the model can read; may be missing
    std::deque<ChatWriter::Picture> unseen_;        // pictures among the tokens that have not been run yet
    std::vector<Sight> sights_;                     // what the model is about to read of them
    bool see(const std::vector<int>& t, int from, int n);  // prepares the pictures that begin among these tokens; false: stopped
    size_t covered_ = 0;        // messages contained in st_ + pending_
    ChatFormat fmt_;
    std::vector<int> stops_;
};

// For `selftest`: whether what a model saves stays with the person it belongs to; people: whole conversations too, on disk and in use, and what comes of plain and damaged ones.
void check_privacy(Model& m, const std::string& dir, const std::vector<int>& ids, bool people, const std::function<void(const char*, bool)>& check);

}  // namespace mk
