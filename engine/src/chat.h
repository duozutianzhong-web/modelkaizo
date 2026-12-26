// Conversations: turns messages into tokens, generates replies, and keeps everything on disk so nothing is read twice.
#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <random>
#include <string>
#include <vector>

#include "activity.h"
#include "chat_format.h"
#include "decode.h"
#include "json.h"
#include "model.h"
#include "search_need.h"
#include "web_search.h"

namespace mk {

class ChatEngine {
public:
    using Emit = std::function<bool(const Json&)>;  // false: the listener is gone, stop generating
    ChatEngine(Model& m, const std::string& dir, WebSearch web = WebSearch());

    Json list() const;
    Json read(const std::string& id) const;
    std::string create();
    void remove(const std::string& id);
    // Answers `text` in conversation `id`. With `again`, the last question is answered anew.
    void send(const std::string& id, std::string text, const Json& options, bool again, const Emit& emit);
    void stop() { stop_ = true; }
    void prepare();  // reads ahead of time what conversations with web search begin with
    Json status() const;
    const Activity& activity() const { return doing_; }

private:
    std::string path(const std::string& id) const;
    void open(const std::string& id, const std::string& state_file);
    void render(ChatWriter& w, const Json& messages, size_t from, bool think) const;
    std::string recall(const std::string& text, Json& shown);
    struct Call { std::string name, goal, page; std::vector<std::string> queries; };
    static std::vector<Call> calls(const std::string& said);
    // Does what the model asked for and returns what it gets to read. Found pages are added to `sources`.
    std::string look_up(const std::vector<Call>& c, const std::string& question, const Json& msgs, Json& sources, const Emit& emit);
    void learn_need();
    void run(const std::vector<int>& t, float* logits, const Emit& emit);
    // What every new conversation with web search begins with, up to the date. It is read once and then kept on disk.
    std::vector<int> beginning(int effort) const;
    // Puts the empty conversation behind `known`, which must have been taken from beginning().
    void begin(const std::vector<int>& known);
    void write_file(const std::string& file, const std::string& data) const;

    Model& m_;
    Activity doing_;
    std::string dir_;
    mutable std::mutex busy_;
    std::atomic<bool> stop_{false}, preparing_{false};
    std::string open_id_;
    std::unique_ptr<State> st_;
    std::vector<int> pending_;  // tokens that belong to the conversation but have not been run yet
    int effort_ = -1;
    int told_ = 0;              // the day on which the model was told how to search the web; 0: not at all
    WebSearch web_;
    std::unique_ptr<SearchNeed> need_;
    double reading_ = 60;       // tokens read per second
    struct Reminder { int from, to, at; };  // tokens [from, to) were repeated at `at`
    std::vector<Reminder> reminders_;
    size_t covered_ = 0;        // messages contained in st_ + pending_
    ChatFormat fmt_;
    std::vector<int> stops_;
    int think_, unthink_, head_end_;
};

}  // namespace mk
