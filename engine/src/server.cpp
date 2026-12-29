#include "server.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <stdexcept>
#include <system_error>
#include <thread>

#include "eyes.h"
#include "models_here.h"
#include "other_model.h"
#include "pc_limits.h"
#include "places.h"
#include "platform.h"
#include "update.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using Sock = SOCKET;
static void close_sock(Sock s) { closesocket(s); }
static Sock own(Sock s) { SetHandleInformation((HANDLE)s, HANDLE_FLAG_INHERIT, 0); return s; }  // not for the programs started by a search
#define MSG_NOSIGNAL 0
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
using Sock = int;
static void close_sock(Sock s) { ::close(s); }
static Sock own(Sock s) { ::fcntl(s, F_SETFD, FD_CLOEXEC); return s; }  // not for the programs started by a search
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#endif

namespace mk {
namespace {
struct Request { std::string method, path, body; std::map<std::string, std::string> head; };

bool send_all(Sock s, const std::string& d) {
    for (size_t i = 0; i < d.size();) { auto n = ::send(s, d.data() + i, (int)std::min<size_t>(d.size() - i, 1 << 20), MSG_NOSIGNAL); if (n <= 0) return false; i += size_t(n); }
    return true;
}
// Where an answer goes: as it is, or sealed, so that a relay learns nothing but its length.
struct Wire {
    Sock s; std::unique_ptr<Tunnel::Answer> box;
    bool begin(int code, const std::string& type) { return send_all(s, "HTTP/1.1 200 OK\r\nContent-Type: " + (box ? "text/plain" : type) + "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n" + (box ? box->head(code, type) : "")); }
    bool send(const std::string& d) { return send_all(s, box ? box->data(d) : d); }
    void end() { if (box) send_all(s, box->end()); }
};
void reply(Sock s, int code, const char* type, const std::string& body) {
    const char* why = code == 200 ? "OK" : code == 400 ? "Bad Request" : code == 401 ? "Unauthorized" : code == 403 ? "Forbidden" : code == 404 ? "Not Found" : "Error";
    std::string all = "HTTP/1.1 " + std::to_string(code) + " " + why + "\r\nContent-Type: " + type + "\r\nContent-Length: " + std::to_string(body.size()) +
        "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\n\r\n" + body;
    send_all(s, all); wipe(all.data(), all.size());  // it can hold a secret
}
void reply(Wire& w, int code, const char* type, const std::string& body) {
    if (w.box) reply(w.s, 200, "text/plain", w.box->whole(code, type, body)); else reply(w.s, code, type, body);
}
bool receive(Sock s, Request& r) {  // leaves somebody's secret only in r
    std::string b; b.reserve(65536 + 16384 + 1); char buf[16384]; size_t end;  // never moves
    while ((end = b.find("\r\n\r\n")) == std::string::npos) { auto n = ::recv(s, buf, sizeof buf, 0); if (n <= 0 || b.size() > 65536) return false; b.append(buf, size_t(n)); }
    size_t e = b.find("\r\n"); const std::string line = b.substr(0, e); const size_t a = line.find(' '), z = line.rfind(' '); if (a == std::string::npos || z <= a) return false;
    r.method = line.substr(0, a); r.path = line.substr(a + 1, z - a - 1); r.path = r.path.substr(0, r.path.find('?'));
    for (size_t p = e + 2; p < end + 2;) {
        const size_t q = b.find("\r\n", p); std::string h = b.substr(p, q - p); const size_t c = h.find(':');
        if (c != std::string::npos) { std::string k = h.substr(0, c), v = h.substr(c + 1); for (char& x : k) x = (char)std::tolower((unsigned char)x); v.erase(0, v.find_first_not_of(' ')); r.head[k] = v; wipe(v.data(), v.size()); }
        wipe(h.data(), h.size());
        p = q + 2;
    }
    const size_t len = std::strtoull(r.head["content-length"].c_str(), nullptr, 10); if (len > (size_t(64) << 20)) return false;
    r.body = b.substr(end + 4); wipe(b.data(), b.size()); wipe(buf, sizeof buf); while (r.body.size() < len) { auto n = ::recv(s, buf, sizeof buf, 0); if (n <= 0) return false; r.body.append(buf, size_t(n)); }
    r.body.resize(len); return true;
}

// A relay hands on requests from outside. Whoever sets one up without our agent is found by what others add.
bool from_outside(const Request& r) {
    for (const char* k : {"x-relay", "forwarded", "x-forwarded-for", "x-forwarded-host", "x-forwarded-proto", "x-real-ip", "via", "cf-ray", "cf-connecting-ip"}) if (r.head.count(k)) return true;
    return false;
}
int code_of(const std::exception& e) { return std::strncmp(e.what(), "no such ", 8) ? 400 : 404; }
std::string error(const std::exception& e) {
    const std::string s = for_guests(e); if (s != e.what()) std::fprintf(stderr, "%s\n", e.what()); return Json::object({{"error", s}}).dump();
}

// Obsidian (notes.h): for the page on this PC only, and only for the person whose PC it is. False: no such address.
bool of_notes(ChatEngine& chat, const Secret& who, const Request& r, const std::function<void(const Json&)>& say) {
    const bool post = r.method == "POST"; const Json q = post ? Json::parse(r.body) : Json(); Notes& n = *chat.notes;
    if (r.path == "/api/notes" && r.method == "GET") {
        Json j = n.settings(), l = Json::array(); for (auto& v : Notes::vaults()) l.a.push_back(Json::object({{"name", v.name}, {"path", v.path}})); j.set("vaults", l); say(j);
    } else if (r.path == "/api/notes" && post) { n.choose(q.str("path"), q.str("folder")); say(n.settings()); }
    else if (r.path == "/api/notes/save" && post) { const Json made = n.save(q.str("title"), q.str("text")); if (const std::string id = q.str("chat"); !id.empty()) chat.saved(who, id, made.str("file")); say(made); }
    else if (r.path == "/api/notes/changes" && r.method == "GET") say(chat.vault->all(31));
    else if (r.path == "/api/notes/undo" && post) { std::vector<std::string> ids; if (const Json* l = q.find("ids")) for (const Json& x : l->a) ids.push_back(x.s); say(chat.vault->undo(ids)); }
    else return false;
    return true;
}

std::atomic<int> listening{0};  // to an answer, until its end has been sent
// A picture or a PDF of the vault for the answer that waits for it, piece by piece, and what the page makes of it. Under the same rule as of_notes().
bool of_file(Sock s, ChatEngine& chat, const Request& r, const std::function<void(const Json&)>& say) {
    const std::string at = "/api/notes/file/"; if (r.path.rfind(at, 0) != 0) return false;
    const std::string id = r.path.substr(at.size()); if (r.method == "POST") { if (r.body.size() > (16 << 20)) throw std::runtime_error("長すぎます"); chat.file_came(id, Json::parse(r.body)); say(Json::object()); return true; }
    if (r.method != "GET") return false;
    File f; f.open(chat.wanted_file(id)); const uint64_t n = f.size(); std::string b(65536, 0);
    if (!send_all(s, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: " + std::to_string(n) + "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n")) return true;
    try { for (uint64_t i = 0; i < n; i += b.size()) { b.resize(size_t(std::min<uint64_t>(b.size(), n - i))); f.read_at(b.data(), b.size(), i); if (!send_all(s, b)) break; } } catch (const std::exception&) {}  // too short: the page sees that
    return true;
}

void handle(Sock s, ChatEngine& chat, const Monitor& monitor, Door& door, Tunnel& tunnel, int port) {
    Request r; if (!receive(s, r)) return;
    // Other web sites open in the same browser must not be able to talk to the engine.
    const std::string p = std::to_string(port), host = r.head["host"], origin = r.head["origin"];
    if (host != "localhost:" + p && host != "127.0.0.1:" + p) return reply(s, 403, "text/plain", "forbidden");
    if (!origin.empty() && origin != "http://" + host) return reply(s, 403, "text/plain", "forbidden");
    Wire w{s, nullptr}; Secret who{}; const bool sealed = r.path == "/api/sealed" || r.path == "/api/sealed/lapse", outside = sealed || from_outside(r); const auto now = Door::clock();
    if (sealed) {  // everything that comes through a relay
        std::optional<Tunnel::Question> q; std::string again; if (r.method != "POST") return reply(s, 404, "text/plain", "not found");
        try { w.box = tunnel.open(r.body, now, q, again); } catch (const std::exception&) { return reply(s, 400, "text/plain", "cannot be opened"); }
        if (!q) return reply(s, 409, "text/plain", again);
        r.method = q->method; r.path = q->path.substr(0, q->path.find('?')); r.head["content-type"] = q->type; who = q->secret; r.body = std::move(q->body);
    } else if (outside && r.path.rfind("/api/", 0) == 0) return reply(s, 403, "application/json", Json::object({{"error", "中継を通すときは、暗号化が要ります。画面を読み込み直してください。"}}).dump());
    const bool post = r.method == "POST", get = r.method == "GET"; const std::string json = "application/json";
    const auto say = [&](const Json& j) { reply(w, 200, "application/json", j.dump()); };
    try {
        if (get) if (const Page* p = r.path == "/" || r.path == "/index.html" ? &kIndexHtml : r.path == "/monitor" ? &kMonitorHtml : r.path == "/documents.js" ? &kDocumentsJs : r.path == "/tunnel.js" ? &kTunnelJs : r.path == "/changes.json" ? &kChangesJson : nullptr) return reply(w, 200, p == &kDocumentsJs || p == &kTunnelJs ? "text/javascript; charset=utf-8" : p == &kChangesJson ? "application/json" : "text/html; charset=utf-8", std::string(reinterpret_cast<const char*>(p->text), p->size));
        if (r.path.rfind("/api/", 0) != 0) return reply(w, 404, "text/plain", "not found");
        // Everything else belongs to somebody. The secret stays in memory, and only while it is needed.
        std::string& given = r.head["x-secret"]; const Secret none{}; const bool known = sealed ? !same(who.b, none.b, sizeof who.b) : read_secret(given, who); wipe(given.data(), given.size());
        if (!known) return reply(w, 401, "application/json", Json::object({{"error", "会話の鍵が届いていません。画面を読み込み直してください。"}}).dump());
        if (post && r.head["content-type"].rfind(json, 0) != 0) return reply(w, 400, "text/plain", "JSON expected");
        const std::string site = r.head["sec-fetch-site"]; const bool at_home = !outside && chat.notes && door.is_own(who) && (site.empty() || site == "same-origin");
        if (get && (r.path == "/api/load" || r.path.rfind("/api/load/", 0) == 0)) {  // with a number: only what is newer
            // What the model does is told to the person it does it for, and to the one whose PC it is.
            const std::string his = chat.status(who).str("answering"); const int64_t from = std::atoll(r.path.c_str() + std::min<size_t>(r.path.size(), 10)); if (door.is_own(who)) { Json j = monitor.json(from); if (at_home) j.set("limits", limits::state()); return say(j); }
            const Json j = monitor.json(from, his.empty() ? Monitor::Stranger : Monitor::Asker); return say(chat.status(who).str("answering") == his ? j : monitor.json(from, Monitor::Stranger));  // else it was the next one's turn meanwhile
        }
        if (get && r.path == "/api/status") { Json j = chat.status(who); if (const std::string t = models_here::title(); !t.empty()) j.set("title", t); j.set("shared", !door.own()); j.set("own", door.is_own(who)); if (at_home) { j.set("vault", chat.notes->settings().str("vault")); j.set("limits", limits::state()); if (const auto e = eyes::state()) j.set("eyes", *e); if (const auto m = other_model::state()) j.set("other", *m); if (const auto m = models_here::job()) j.set("job", *m); } if (!outside) if (const auto u = update::state()) j.set("update", *u); return say(j); }
        if (post && r.path == "/api/update") { if (outside) return reply(w, 403, "application/json", Json::object({{"error", "更新できるのは、modelkaizoが動いているPCの画面からだけです。"}}).dump()); update::change(Json::parse(r.body)); return say(Json::object()); }
        if (post && r.path == "/api/eyes") {
            if (!at_home) return reply(w, 403, "application/json", Json::object({{"error", "ファイルを追加できるのは、modelkaizoを動かしているPCの画面だけです。"}}).dump());
            const auto l = update::question(); eyes::change(Json::parse(r.body)); return say(eyes::state().value_or(Json::object()));
        }
        if ((get || post) && r.path == "/api/models") {
            if (!at_home) return reply(w, 403, "application/json", Json::object({{"error", "モデルを消したり足したりできるのは、modelkaizoを動かしているPCの画面だけです。"}}).dump());
            const auto l = update::question(); if (post) models_here::change(Json::parse(r.body));
            return say(models_here::state());  // the answer goes out before the program can end
        }
        if (post && (r.path == "/api/models/find" || r.path == "/api/models/look")) {  // both ask the hub, and take seconds
            if (!at_home) return reply(w, 403, "application/json", Json::object({{"error", "モデルを探せるのは、modelkaizoを動かしているPCの画面だけです。"}}).dump());
            const Json q = Json::parse(r.body); return say(r.path == "/api/models/find" ? models_here::find(q) : models_here::look(q));
        }
        if (post && r.path == "/api/model") {
            if (!at_home) return reply(w, 403, "application/json", Json::object({{"error", "モデルを替えられるのは、modelkaizoを動かしているPCの画面だけです。"}}).dump());
            const auto l = update::question(); const Json q = Json::parse(r.body); if (!q.find("measure")) other_model::change(q); else if (chat.idle()) other_model::measure();
            return say(other_model::state().value_or(Json::object()));
        }
        if (r.path == "/api/limits" && (get || post)) {
            if (!at_home) return reply(w, 403, "application/json", Json::object({{"error", "使う量の上限を変えられるのは、modelkaizoを動かしているPCの画面だけです。"}}).dump());
            const auto l = update::question(); if (post) limits::change(Json::parse(r.body)); return say(limits::state(get));  // the answer goes out before the program can end for it
        }
        if (r.path.rfind("/api/notes", 0) == 0) {
            if (!at_home) return reply(w, 403, "application/json", Json::object({{"error", "保管庫を使えるのは、modelkaizoを動かしているPCの画面だけです。"}}).dump());
            if (of_file(s, chat, r, say) || of_notes(chat, who, r, say)) return;
        }
        // What was read in notes does not leave the PC with the conversation, not even for the same person.
        if (outside) {
            const std::string id = r.path.rfind("/api/chats/", 0) == 0 && !post && r.method != "DELETE" ? r.path.substr(11, r.path.find('/', 11) - 11) : post && r.path == "/api/send" ? Json::parse(r.body).str("chat") : "";
            if (!id.empty() && chat.private_to_pc(who, id)) return reply(w, 403, "application/json", Json::object({{"error", "Obsidianのノートを読んだ会話は、modelkaizoを動かしているPCの画面でだけ開けます。"}}).dump());
        }
        const auto question = [&] { Json q = Json::parse(r.body); if (!at_home) if (Json* o = const_cast<Json*>(q.find("options")); o && o->type == Json::Object) o->set("notes", false); return q; };  // only the page on this PC may have notes read
        // A code is worth a secret, or the conversations from before there were any.
        if (post && r.path == "/api/enter") {
            const auto e = door.enter(Json::parse(r.body).str("code"), outside);
            if (!e) return reply(w, 403, "application/json", Json::object({{"error", "このリンクはもう使えません。使えるのは1回だけで、1時間以内です。新しいリンクを作ってください。"}}).dump());
            if (e->kind == Door::Old) { const int n = chat.adopt(who); return say(Json::object({{"adopted", n}, {"left", chat.plain()}})); }
            std::string h = hex(e->secret.b, sizeof e->secret.b), answer; answer.reserve(128); answer += "{\"secret\":\""; answer += h; answer += e->kind == Door::Own ? "\",\"own\":true}" : "\",\"own\":false}"; reply(w, 200, "application/json", answer); wipe(h.data(), h.size()); return wipe(answer.data(), answer.size());
        }
        if (post && r.path == "/api/code") return say(Json::object({{"code", door.code(Door::Passed, &who)}}));
        if (get && r.path == "/api/chats") return say(chat.list(who));
        // Listens to the answer that is being written there. What the conversation says of it is not complete yet and is left out by the listener.
        auto follow = [&](const std::string& id, const std::shared_ptr<Answer>& a) {
            struct Listens { Listens() { listening++; } ~Listens() { listening--; } } here; const auto send = [&](const std::string& d) { return w.send(d); };
            if (w.begin(200, "text/event-stream; charset=utf-8")) a ? a->follow(send) : (void)send(Answer::line(Json::object({{"type", "none"}, {"id", id}})));
            w.end();
        };
        if (get && r.path.rfind("/api/chats/", 0) == 0) {
            std::string id = r.path.substr(11); if (const size_t e = id.find("/live"); e != std::string::npos && e + 5 == id.size()) { id.resize(e); return follow(id, chat.live(who, id)); }
            if (const size_t e = id.find("/files/"); e != std::string::npos) return reply(w, 200, "text/plain; charset=utf-8", chat.file(who, id.substr(0, e), id.substr(e + 7)));
            const bool live = chat.live(who, id) != nullptr; Json c = chat.read(who, id); c.set("live", live); if (at_home) chat.vault->show(c); return say(c);  // in this order: what is not live any more is complete
        }
        if (r.method == "DELETE" && r.path.rfind("/api/chats/", 0) == 0) { Json left = Json::array(); for (auto& x : chat.remove(who, r.path.substr(11))) left.a.push_back(x); return say(Json::object({{"left", left}})); }
        if (r.path == "/api/place") {  // where the files are is only told on this PC
            const bool own = door.is_own(who); bool done = true; if (post) { done = chat.lighten(who, own); if (own) places::clean_data(true); }
            Json j = chat.taken(who, own, own && !outside); if (!done) j.set("later", true); return say(j);
        }
        if (get && r.path == "/api/rules") return say(Json::object({{"text", chat.rules(who)}}));
        if (post && r.path == "/api/rules") { chat.set_rules(who, Json::parse(r.body).str("text")); return say(Json::object()); }
        if (post && r.path == "/api/find") return say(chat.search(who, Json::parse(r.body).str("text"), outside));
        if (post && r.path == "/api/files") return say(chat.add_file(who, Json::parse(r.body)));
        if (post && r.path == "/api/early") { Json q = question(); if (outside) q.set("typed", false); return say(chat.read_early(who, q)); }  // what is only typed so far is not taken through a relay
        if (get && r.path.rfind("/api/files/", 0) == 0) return say(chat.prepare_file(who, r.path.substr(11)));
        if (r.method == "DELETE" && r.path.rfind("/api/files/", 0) == 0) { chat.remove_file(who, r.path.substr(11)); return say(Json::object()); }
        if (post && r.path.rfind("/api/chats/", 0) == 0) { chat.rename(who, r.path.substr(11), Json::parse(r.body).str("title")); return say(Json::object()); }
        if (post && r.path == "/api/answer-now") { chat.hurry(who, Json::parse(r.body).str("chat")); return say(Json::object()); }
        if (post && r.path == "/api/stop") { chat.stop(who, Json::parse(r.body).str("chat")); return say(Json::object()); }
        if (post && r.path == "/api/send") { const Json q = question(); const auto a = [&] { const auto l = update::question(); return chat.ask(who, q); }(); return follow(a ? a->id : q.str("chat"), a); }
        reply(w, 404, "text/plain", "not found");
    } catch (const std::exception& e) { reply(w, code_of(e), "application/json", error(e)); }
}
}  // namespace

void serve(ChatEngine& chat, Monitor& monitor, Door& door, Tunnel& tunnel, int port, bool guided) {
#ifdef _WIN32
    WSADATA w; if (WSAStartup(MAKEWORD(2, 2), &w)) throw std::runtime_error("cannot start networking");
    const DWORD patience = 60000;
#else
    const timeval patience{60, 0};  // with a browser that says or takes nothing
#endif
    Sock l = own(::socket(AF_INET, SOCK_STREAM, 0)); int on = 1;
#ifndef _WIN32
    ::setsockopt(l, SOL_SOCKET, SO_REUSEADDR, (const char*)&on, sizeof on);
#endif
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int others = guided ? kPorts - 1 : 0; bool bound; while (!(bound = !::bind(l, (sockaddr*)&a, sizeof a)) && others-- > 0) a.sin_port = htons((uint16_t)++port);
    if (!bound || ::listen(l, 16)) { close_sock(l); throw std::runtime_error("port " + std::to_string(port) + " is in use; choose another with --port"); }
    const std::string address = "http://127.0.0.1:" + std::to_string(port); const auto url = [&] { return address + (door.own() ? "/#code=" + door.code(Door::Own) : ""); };  // each is good for one browser
    if (guided) std::printf("\n準備ができました。ブラウザの画面でお使いください。\n  画面が開かないときは、ブラウザに次のアドレスを入力してください(1時間以内に1回だけ使えます)\n  %s\n  終わるときは、この窓を閉じてください。\n", url().c_str()); else std::printf("ブラウザで開いてください: %s\n", url().c_str());
    std::fflush(stdout); if (guided && !update::page_is_open()) open_browser(url());
    std::thread([&chat] { chat.work(); }).detach(); std::thread([&tunnel] { for (;;) { std::this_thread::sleep_for(std::chrono::minutes(1)); tunnel.turn(Door::clock()); } }).detach();
    update::serving(port, [&chat] { return chat.idle() && !listening; }); limits::works(); other_model::works(); models_here::works();
    for (;;) {
        Sock s = own(::accept(l, nullptr, nullptr)); if (s == (Sock)-1) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue; }  // too many are open
        ::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&on, sizeof on);
        for (int way : {SO_RCVTIMEO, SO_SNDTIMEO}) ::setsockopt(s, SOL_SOCKET, way, (const char*)&patience, sizeof patience);
        try { std::thread([s, &chat, &monitor, &door, &tunnel, port] { try { handle(s, chat, monitor, door, tunnel, port); } catch (...) {} close_sock(s); }).detach(); } catch (const std::system_error&) { close_sock(s); }
    }
}
}  // namespace mk
