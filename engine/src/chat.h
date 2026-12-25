// Conversations: turns messages into tokens, generates replies, and keeps everything on disk so nothing is read twice.
#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <random>
#include <string>
#include <vector>

#include "json.h"
#include "model.h"

namespace mk {

struct Sampling { double temperature = 1.0, top_p = 0.95; int top_k = 20; uint64_t seed = 0; };
int sample(const float* logits, int n, const Sampling& s, std::mt19937_64& rng);

class ChatEngine {
public:
    using Emit = std::function<bool(const Json&)>;  // false: the listener is gone, stop generating
    ChatEngine(Model& m, const std::string& dir);

    Json list() const;
    Json read(const std::string& id) const;
    std::string create();
    void remove(const std::string& id);
    // Answers `text` in conversation `id`. With `again`, the last question is answered anew.
    void send(const std::string& id, std::string text, const Json& options, bool again, const Emit& emit);
    void stop() { stop_ = true; }
    Json status() const;

private:
    std::string path(const std::string& id) const;
    void open(const std::string& id, const std::string& state_file);
    void put_text(std::vector<int>& t, const std::string& role, const std::string& text) const;
    std::vector<int> render(const Json& messages, size_t from) const;
    std::string recall(const std::string& text) const;
    void run(const std::vector<int>& t, float* logits, const Emit& emit);
    void write_file(const std::string& file, const std::string& data) const;

    Model& m_;
    std::string dir_;
    std::mutex busy_;
    std::atomic<bool> stop_{false};
    std::string open_id_;
    std::unique_ptr<State> st_;
    std::vector<int> pending_;  // tokens that belong to the conversation but have not been run yet
    int effort_ = -1;
    size_t covered_ = 0;        // messages contained in st_ + pending_
    int im_start_, im_end_, eos_, think_, unthink_;
};

}  // namespace mk
