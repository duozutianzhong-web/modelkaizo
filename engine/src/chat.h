// Conversations: turns messages into tokens, generates replies, and keeps everything on disk so nothing is read twice.
// Questions are answered one after the other on a thread of their own, whether or not anybody is listening.
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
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
#include "web_search.h"

namespace mk {

class ChatEngine {
public:
    // Begins without a model. Everything that only concerns the text of conversations works all the same.
    explicit ChatEngine(const std::string& dir, WebSearch web = WebSearch());
    void begin_with(const Options& o);  // opens the first model at once; only before work()
    // Asks for another model. The present one finishes its answer, then it is given up with RAM, threads and files, and the other one is
    // opened; if that fails, the present one again, and status() says why as "trouble". Questions wait meanwhile.
    void use(const Options& o);
    Json facts() const;                 // about the model, for the page /monitor

    Json list() const;
    Json read(const std::string& id) const;
    // The conversations that contain all of the words: [{id}], and if one is in a message {at: its number, before, hit, after}.
    Json search(const std::string& words) const;
    void remove(const std::string& id);
    void rename(const std::string& id, const std::string& title);
    // What the user wants the model to keep to in every conversation.
    std::string rules() const;
    void set_rules(const std::string& text);
    // Files that come with questions. add_file: {name, size, text, pages}, or for a picture {name, size, kind: "image", width, height, rgb, view},
    // rgb: its pixels in base64, view: a small JPEG as data URL; returns {id, name, kind, size, tokens} and pages or width and height. A file
    // nobody asks anything about is removed after two days. file: the text, or the view, of one that belongs to conversation `chat`.
    Json add_file(const Json& request);
    void remove_file(const std::string& id);
    std::string file(const std::string& chat, const std::string& id) const;
    // Puts a question where its turn will come. chat: the conversation; none, or an unknown one with `new`, begins one. text: the question,
    // files: [id] that come with it; with `again` they replace the last question, or without both that
    // one is answered anew. more: the reply to it, which was stopped and says {more: true}, goes on. key: a request with the same key as the
    // last one is that request, sent once more because the reply was lost; then the result is what live() returns.
    std::shared_ptr<Answer> ask(const Json& request);
    std::shared_ptr<Answer> live(const std::string& id) const;  // what is being written or waits in this conversation, if anything
    void hurry(const std::string& id);  // enough thought: the reply is to begin
    void stop(const std::string& id);  // the answer in this conversation; a question that still waits is withdrawn. No id: what is being written.
    void work();                       // answers what is asked; never returns
    Json status() const;
    const Activity& activity() const { return doing_; }

private:
    using Emit = std::function<void(const Json&)>;
    std::string path(const std::string& id) const;
    std::string file_path(const std::string& chat, const std::string& id) const;  // no chat: of a file no question has taken along yet
    std::string words(const std::string& chat, const Json& question) const;       // what the model reads of it
    std::string read_text(const std::string& id) const;  // chat.json as it is
    std::string create(std::string id);
    void discard(const std::string& id) const;
    void take(std::shared_ptr<Model> m);                 // puts it to work, or none, in place of the one before
    void change(std::unique_lock<std::mutex>& l);        // to the model that is wished for
    std::shared_ptr<Answer> find(const std::string& id) const;
    void line_up() const;                                // tells the questions that wait how many are before them
    void prepare();                                      // reads ahead of time what conversations with web search begin with
    Json answer(Answer& a);                              // returns the last event
    bool keep(const Answer& a, Json& chat) const;        // false: the conversation has been deleted meanwhile
    void close() { st_.reset(); open_id_.clear(); }
    void open(const std::string& id, const std::string& state_file);
    bool reopen(bool in_thought);  // takes back the end of the last reply; false: nothing would be left to run
    void render(ChatWriter& w, const std::string& id, const Json& messages, size_t from, bool think) const;
    std::string recall(const std::string& text, Json& shown);
    struct Call { std::string name, goal, page; std::vector<std::string> queries; };
    static std::vector<Call> calls(const std::string& said);
    // Does what the model asked for and returns what it gets to read. Found pages are added to `sources`.
    std::string look_up(std::vector<Call> c, const std::string& question, const Json& msgs, Json& sources, const Emit& emit);
    void learn_need();
    void run(const std::vector<int>& t, float* logits, const Emit& emit);
    // What every new conversation with web search begins with, up to the date. It is read once and then kept on disk.
    std::vector<int> beginning(int effort) const;
    // Puts the empty conversation behind `known`, which must have been taken from beginning().
    void begin(const std::vector<int>& known);
    void write_file(const std::string& file, const std::string& data) const;

    // Replaced by the working thread only, which holds queue_ meanwhile. Other threads look at the model under queue_ or hold a share of it.
    std::shared_ptr<Model> m_; Options used_; uint64_t mark_ = 0;  // used_: how it was opened; mark_: tells it from others
    std::optional<Options> wish_; std::string loading_, trouble_;  // guarded by queue_. The file that is being opened; why the last one could not be
    Activity doing_;
    std::string dir_;
    mutable std::mutex queue_, files_;  // files_: held for a moment while chat.json is read or replaced
    std::condition_variable more_;
    std::shared_ptr<Answer> now_;       // this and the next two are guarded by queue_
    std::deque<std::shared_ptr<Answer>> waiting_;
    bool preparing_ = true;
    std::atomic<bool> stop_{false}, hurry_{false};
    // The conversation in memory. It belongs to the working thread as long as that is preparing or answering, then to who holds queue_.
    std::string open_id_, from_;        // from_: the file with the saved state it continues
    std::unique_ptr<State> st_;
    std::vector<int> pending_;  // tokens that belong to the conversation but have not been run yet
    int effort_ = -1;
    int told_ = 0;              // the day on which the model was told how to search the web; 0: not at all
    int rules_ = 0, rules_at_ = 0;  // which rules it was told, and at which token; 0: none
    WebSearch web_;
    std::unique_ptr<SearchNeed> need_;
    double reading_ = 60;       // tokens read per second
    struct Reminder { int from, to, at; };  // tokens [from, to) were repeated at `at`
    std::vector<Reminder> reminders_;
    size_t covered_ = 0;        // messages contained in st_ + pending_
    ChatFormat fmt_;
    std::vector<int> stops_;
    int think_ = -1, unthink_ = -1, head_end_ = -1;
};

}  // namespace mk
