// Pictures and PDFs that lie in the vault with the notes. The page on this PC turns them into pixels and text, as it does with files that are
// attached to a question: the answer that wants one says so in an event, the page fetches the bytes, and the answer waits for what it makes of them.
#include <algorithm>
#include <chrono>

#include "chat.h"
#include "crypt.h"
#include "platform.h"
#include "text_find.h"
#include "unicode.h"
#include "vault_links.h"

namespace fs = std::filesystem;
namespace mk {
namespace {
constexpr uint64_t kLargestPdf = 50 << 20, kLargestPicture = 30 << 20; constexpr double kWaits = 20;  // seconds
constexpr size_t kPictures = 4, kPdfs = 3, kWithSearch = 2, kNamed = 5;  // pictures in an answer; PDFs at once; files that come with what a search finds; names that are told
std::string file_of(const std::string& path) { return path.substr(path.rfind('/') + 1); }
std::string alike(const std::string& s) { return folded(composed(s)); }
size_t signs(const std::string& s) { return (size_t)std::count_if(s.begin(), s.end(), [](char c) { return ((unsigned char)c & 0xC0) != 0x80; }); }
std::string bare(const std::string& path) { const std::string n = file_of(path); return n.substr(0, n.rfind('.')); }
}  // namespace

bool Notes::of_kind(const std::string& path, bool& picture) {
    const size_t dot = path.rfind('.'); if (dot == path.npos) return false;
    const std::string e = folded(path.substr(dot + 1)); picture = e == "png" || e == "jpg" || e == "jpeg" || e == "webp" || e == "gif" || e == "bmp" || e == "avif"; return picture || e == "pdf";
}
bool Notes::names_file(const std::string& name) { bool picture; return of_kind(name.substr(0, name.find_first_of("#|")), picture); }
std::vector<std::string> Notes::files(bool wait, bool fresh) {
    std::unique_lock<std::mutex> l(m_); if (path_.empty()) return {};
    if (fresh || (!listed_ && wanted_ == done_)) start();
    const uint64_t w = wanted_; const double until = now_s() + (wait ? 2.5 : 0); while (now_s() < until && !end_ && (fresh ? done_ < w : !listed_)) turn_.wait_for(l, std::chrono::milliseconds(100));
    return files_;
}
std::optional<Notes::File> Notes::file(const std::string& name) {
    std::string s = name; const auto strip = [&] { const char* const signs = " []\"'!"; s.erase(0, std::min(s.size(), s.find_first_not_of(signs))); s.resize(s.find_last_not_of(signs) + 1); }; strip(); File f;
    s.resize(std::min(s.find('|'), s.size())); if (const size_t h = s.rfind("#page="); h != s.npos) { f.page = std::max(0, std::atoi(s.c_str() + h + 6)); s.resize(h); }
    strip(); const std::string want = alike(s); const bool whole = of_kind(s, f.picture); if (want.empty()) return {};
    for (const bool fresh : {false, true}) {
        if (fresh && !whole) break;
        const auto all = files(true, fresh); f.path = link_finder(all)(s, "");
        for (auto& x : all) if (f.path.empty() && alike(whole ? file_of(x) : bare(x)) == want) f.path = x;
        if (!whole && signs(want) > 2) for (auto& x : all) if (f.path.empty() && alike(bare(x)).find(want) != want.npos) f.path = x;
        if (!f.path.empty() && of_kind(f.path, f.picture)) return f;
    }
    return {};
}
std::vector<Notes::File> Notes::files_of(const WebSource& note) {
    std::string s; for (auto& e : note.excerpts) s += e + "\n"; if (s.find("[[") == s.npos && s.find("](") == s.npos) return {};
    std::vector<File> r; for (auto& x : files_in(s, note.place, files())) { File f{x.path, x.page}; if (of_kind(f.path, f.picture)) r.push_back(f); }
    return r;
}
std::vector<Notes::File> Notes::files_named(const std::string& text) {
    std::vector<File> r; if (text.find('.') == text.npos) return r;
    const std::string in = alike(text); for (auto& x : files()) if (File f{x}; in.find(alike(file_of(x))) != in.npos && of_kind(x, f.picture)) r.push_back(f);
    std::stable_sort(r.begin(), r.end(), [](auto& a, auto& b) { return file_of(a.path).size() > file_of(b.path).size(); }); return r;  // my plan.pdf before plan.pdf
}
std::vector<Notes::File> Notes::files_like(const std::vector<std::string>& queries) {
    std::vector<std::vector<std::string>> want; for (auto& q : queries) { std::vector<std::string> l = folded_words(composed(q)); if (std::any_of(l.begin(), l.end(), [](auto& x) { return signs(x) > 1; })) want.push_back(std::move(l)); }
    std::vector<File> r; if (!want.empty()) for (auto& x : files()) {
        const std::string name = alike(file_of(x)); File f{x}; if (r.size() < kNamed && of_kind(x, f.picture) && std::any_of(want.begin(), want.end(), [&](auto& l) { return std::all_of(l.begin(), l.end(), [&](auto& w) { return name.find(w) != name.npos; }); })) r.push_back(f);
    }
    return r;
}
std::string Notes::file_at(File& f) const {
    std::unique_lock<std::mutex> l(m_); const std::string path = path_; l.unlock(); std::error_code ec; const fs::path base = path.empty() ? fs::path() : fs::canonical(long_path(path), ec), p = long_path(utf8(base / fs_path(f.path)));
    try { if (path.empty() || ec) throw 0; inside(base, p.parent_path()); if (fs::symlink_status(p, ec).type() != fs::file_type::regular) throw 0; } catch (...) { throw std::runtime_error("it is not there any more"); }
    if (in_cloud(p)) throw std::runtime_error("it lies only online (OneDrive). Ask the user to open it once");
    f.size = fs::file_size(p, ec); if (ec || !f.size) throw std::runtime_error("it is empty or held by another program"); if (f.size > (f.picture ? kLargestPicture : kLargestPdf)) throw std::runtime_error("it is too large");
    return utf8(p);
}
WebSource Notes::of_file(const File& f, std::string s, const std::string& about) const {
    WebSource r; r.url = link(settings().str("vault"), f.path); r.title = file_of(f.path); r.place = f.path;
    if (const std::string mark = "[p. " + std::to_string(f.page) + "]\n"; f.page) if (const size_t a = s.starts_with(mark) ? 0 : s.find("\n" + mark); a != s.npos) { const size_t e = s.find("\n[p. " + std::to_string(f.page + 1) + "]\n", a); s = s.substr(a, e == s.npos ? e : e - a); }
    if (!s.empty()) r.excerpts = cut(std::move(s), about);
    return r;
}

// --- The answer asks, the page brings
std::string ChatEngine::wanted_file(const std::string& id) {
    Notes::File f; { std::lock_guard<std::mutex> l(file_m_); if (file_id_.empty() || id != file_id_) throw std::runtime_error("no such file"); f = file_; file_taken_ = true; }
    try { return notes->file_at(f); } catch (const std::exception&) { throw std::runtime_error("no such file"); }
}
void ChatEngine::file_came(const std::string& id, Json made) {
    { std::lock_guard<std::mutex> l(file_m_); if (file_id_.empty() || id != file_id_) throw std::runtime_error("no such file"); file_id_.clear(); file_made_ = std::move(made); } file_came_.notify_all();
}
// What the page has made of it. Throws with a sentence for the model.
Json ChatEngine::fetch_file(Notes::File& f, const Emit& emit) {
    notes->file_at(f); if (nobody_) throw std::runtime_error("no page is open that could do it");
    std::unique_lock<std::mutex> l(file_m_); unsigned char b[16]; random_bytes(b, sizeof b); const std::string id = file_id_ = hex(b, sizeof b); file_ = f; file_taken_ = false; file_made_ = Json(); l.unlock();
    emit(Json::object({{"type", "file"}, {"id", id}, {"name", file_of(f.path)}, {"kind", f.picture ? "image" : "pdf"}}));
    const double until = now_s() + kWaits; l.lock(); while (!file_id_.empty() && now_s() < until && !stop_) file_came_.wait_for(l, std::chrono::milliseconds(100));
    if (std::exchange(file_id_, "").empty()) { Json r = std::move(file_made_); l.unlock(); if (r.find("error")) { std::string why = r.str("error").substr(0, 300); while (!why.empty() && !valid_utf8(why)) why.pop_back(); std::replace(why.begin(), why.end(), '\n', ' '); throw std::runtime_error(why); } return r; }
    if (stop_) throw std::runtime_error("the answer was stopped");
    nobody_ = !file_taken_; throw std::runtime_error(nobody_ ? "no page is open that could do it" : "it took too long");
}
bool ChatEngine::shows() const { return eyes_ && !fmt_.quoted; }
bool ChatEngine::seen_before(const Room& r, const Json& msgs, const Notes::File& f) const {
    const auto same = [&](const Json& x) { return x.str("note") == f.path && (uint64_t)x.num("size") == f.size && can_see(r, x); }; if (std::any_of(brought_.begin(), brought_.end(), same)) return true;
    for (const Json& m : msgs.a) if (const Json* l = m.find("steps")) for (const Json& s : l->a) if (const Json* files = s.find("files")) if (std::any_of(files->a.begin(), files->a.end(), same)) return true;
    return false;
}
// Reads files: a PDF becomes one more source in `to`, a picture one in `pictures`. Returns what is to be said of the others.
std::string ChatEngine::read_files(std::vector<Notes::File> files, const std::string& about, const Json& msgs, std::vector<WebSource>& to, std::vector<WebSource>& pictures, const Emit& emit) {
    std::string said; size_t pdfs = 0; const Room here = open_; const auto say = [&](const Notes::File& f, const std::string& s) { said += (said.empty() ? "" : "\n") + f.path + " " + s; };
    for (auto& f : files) {
        if (stop_) break;
        if (f.picture && !shows()) { say(f, "is a picture. You cannot see it."); continue; }
        if (f.picture ? brought_.size() >= kPictures : pdfs >= kPdfs) { say(f, "was not opened: too many files at once."); continue; }
        try {
            if (f.picture) { notes->file_at(f); if (seen_before(here, msgs, f)) { say(f, "was shown to you above."); continue; } }
            pdfs += !f.picture; Json q = fetch_file(f, emit); q.set("name", file_of(f.path)); q.set("size", (int64_t)f.size); WebSource x;
            if (f.picture) {
                q.set("kind", "image"); if (eyes_->fit((int)q.num("width"), (int)q.num("height")).tokens > st_->capacity / 8) { say(f, "is too large a picture for this memory."); continue; }
                std::lock_guard<std::mutex> l(queue_); if (!now_ || now_->gone) break;  // nothing is written into what has been deleted
                fs::create_directories(fs_path(here.dir + "/files")); Json head = take_file(here, q); head.set("note", f.path); brought_.push_back(head); x = notes->of_file(f, "", ""); pictures.push_back(x);
            } else {
                std::string s = q.str("text"); if (s.find_first_not_of(" \n") == s.npos) { say(f, "has no text that can be read, only pictures of pages."); continue; }
                if (s.size() > 12000000) s.resize(12000000);
                std::erase(s, ChatWriter::kPlace); x = notes->of_file(f, std::move(s), about); to.push_back(std::move(x));
            }
        } catch (const std::exception& e) { say(f, "could not be read: " + for_guests(e) + "."); }
    }
    return said;
}
// The files that go with a call: the one it names, or those of the note that was read.
std::vector<Notes::File> ChatEngine::files_for(const Call& c, const std::string& question, const Notes::Found& f, bool aside, std::string& names) {
    std::vector<Notes::File> r; const auto add = [&](const std::vector<Notes::File>& l, size_t most) { for (auto& x : l) if (r.size() < most && std::none_of(r.begin(), r.end(), [&](auto& y) { return y.path == x.path && y.page == x.page; })) r.push_back(x); };
    if (c.name == "open_note") { if (!f.notes.empty()) add(notes->files_of(f.notes[0]), kPictures + kPdfs + kNamed); return r; }
    std::string all = question; for (auto& q : c.queries) all += "\n" + q; add(notes->files_named(all + "\n" + c.goal), kWithSearch); if (aside || !r.empty()) return r;
    auto words = c.queries; words.emplace_back(); for (auto& x : Notes::subjects(question)) words.back() += x + " ";
    auto like = notes->files_like(words); const bool only_talks = std::all_of(f.notes.begin(), f.notes.end(), [&](auto& x) { return notes->of_talk(x.place); });  // that somebody asked about a file does not answer what is in it
    if (only_talks && !like.empty()) add({like[0]}, kWithSearch);
    if (!f.notes.empty()) add(notes->files_of(f.notes[0]), kWithSearch);
    for (auto& x : like) if (std::none_of(r.begin(), r.end(), [&](auto& y) { return y.path == x.path; })) names += (names.empty() ? "" : ", ") + x.path;
    return r;
}
std::string ChatEngine::result_of(const Room& r, const Json& step) const {  // with its pictures, as the model reads it
    std::string s = step.str("result"); if (const Json* l = step.find("files")) { s += "\n\n"; for (const Json& f : l->a) s += can_see(r, f) && shows() ? ChatWriter::place_of(place(f)) : "(A picture. You cannot see it.)"; } return s;
}

}  // namespace mk
