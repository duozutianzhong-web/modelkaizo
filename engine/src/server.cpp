#include "server.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <stdexcept>
#include <system_error>
#include <thread>

#include "platform.h"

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
void reply(Sock s, int code, const char* type, const std::string& body) {
    const char* why = code == 200 ? "OK" : code == 400 ? "Bad Request" : code == 403 ? "Forbidden" : code == 404 ? "Not Found" : "Error";
    send_all(s, "HTTP/1.1 " + std::to_string(code) + " " + why + "\r\nContent-Type: " + type + "\r\nContent-Length: " + std::to_string(body.size()) +
        "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\n\r\n" + body);
}
bool receive(Sock s, Request& r) {
    std::string b; char buf[16384]; size_t end;
    while ((end = b.find("\r\n\r\n")) == std::string::npos) { auto n = ::recv(s, buf, sizeof buf, 0); if (n <= 0 || b.size() > 65536) return false; b.append(buf, size_t(n)); }
    size_t e = b.find("\r\n"); const std::string line = b.substr(0, e); const size_t a = line.find(' '), z = line.rfind(' '); if (a == std::string::npos || z <= a) return false;
    r.method = line.substr(0, a); r.path = line.substr(a + 1, z - a - 1); r.path = r.path.substr(0, r.path.find('?'));
    for (size_t p = e + 2; p < end + 2;) {
        const size_t q = b.find("\r\n", p); const std::string h = b.substr(p, q - p); const size_t c = h.find(':');
        if (c != std::string::npos) { std::string k = h.substr(0, c), v = h.substr(c + 1); for (char& x : k) x = (char)std::tolower((unsigned char)x); v.erase(0, v.find_first_not_of(' ')); r.head[k] = v; }
        p = q + 2;
    }
    const size_t len = std::strtoull(r.head["content-length"].c_str(), nullptr, 10); if (len > (size_t(64) << 20)) return false;
    r.body = b.substr(end + 4); while (r.body.size() < len) { auto n = ::recv(s, buf, sizeof buf, 0); if (n <= 0) return false; r.body.append(buf, size_t(n)); }
    r.body.resize(len); return true;
}

void handle(Sock s, ChatEngine& chat, const Monitor& monitor, int port) {
    Request r; if (!receive(s, r)) return;
    // Other web sites open in the same browser must not be able to talk to the engine.
    const std::string p = std::to_string(port), host = r.head["host"], origin = r.head["origin"];
    if (host != "localhost:" + p && host != "127.0.0.1:" + p) return reply(s, 403, "text/plain", "forbidden");
    if (!origin.empty() && origin != "http://" + host) return reply(s, 403, "text/plain", "forbidden");
    const bool post = r.method == "POST"; const std::string json = "application/json";
    try {
        if (post && r.head["content-type"].rfind(json, 0) != 0) return reply(s, 400, "text/plain", "JSON expected");
        if (r.method == "GET") if (const Page* p = r.path == "/" || r.path == "/index.html" ? &kIndexHtml : r.path == "/monitor" ? &kMonitorHtml : r.path == "/documents.js" ? &kDocumentsJs : nullptr) return reply(s, 200, p == &kDocumentsJs ? "text/javascript; charset=utf-8" : "text/html; charset=utf-8", std::string(reinterpret_cast<const char*>(p->text), p->size));
        if (r.method == "GET" && r.path == "/api/load") return reply(s, 200, "application/json", monitor.json().dump());
        if (r.method == "GET" && r.path.rfind("/api/load/", 0) == 0) return reply(s, 200, "application/json", monitor.json(std::atoll(r.path.c_str() + 10)).dump());  // only what is newer
        if (r.method == "GET" && r.path == "/api/status") return reply(s, 200, "application/json", chat.status().dump());
        if (r.method == "GET" && r.path == "/api/chats") return reply(s, 200, "application/json", chat.list().dump());
        // Listens to the answer that is being written there. What the conversation says of it is not complete yet and is left out by the listener.
        auto follow = [&](const std::string& id, const std::shared_ptr<Answer>& a) {
            const auto send = [&](const std::string& d) { return send_all(s, d); };
            if (send("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream; charset=utf-8\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n")) a ? a->follow(send) : (void)send(Answer::line(Json::object({{"type", "none"}, {"id", id}})));
        };
        if (r.method == "GET" && r.path.rfind("/api/chats/", 0) == 0) {
            std::string id = r.path.substr(11); if (const size_t e = id.find("/live"); e != std::string::npos && e + 5 == id.size()) { id.resize(e); return follow(id, chat.live(id)); }
            if (const size_t e = id.find("/files/"); e != std::string::npos) return reply(s, 200, "text/plain; charset=utf-8", chat.file(id.substr(0, e), id.substr(e + 7)));
            const bool live = chat.live(id) != nullptr; Json c = chat.read(id); c.set("live", live); return reply(s, 200, "application/json", c.dump());  // in this order: what is not live any more is complete
        }
        if (r.method == "DELETE" && r.path.rfind("/api/chats/", 0) == 0) { chat.remove(r.path.substr(11)); return reply(s, 200, "application/json", "{}"); }
        if (r.method == "GET" && r.path == "/api/rules") return reply(s, 200, "application/json", Json::object({{"text", chat.rules()}}).dump());
        if (post && r.path == "/api/rules") { chat.set_rules(Json::parse(r.body).str("text")); return reply(s, 200, "application/json", "{}"); }
        if (post && r.path == "/api/find") return reply(s, 200, "application/json", chat.search(Json::parse(r.body).str("text")).dump());
        if (post && r.path == "/api/files") return reply(s, 200, "application/json", chat.add_file(Json::parse(r.body)).dump());
        if (post && r.path == "/api/early") return reply(s, 200, "application/json", chat.read_early(Json::parse(r.body)).dump());
        if (r.method == "GET" && r.path.rfind("/api/files/", 0) == 0) return reply(s, 200, "application/json", chat.prepare_file(r.path.substr(11)).dump());
        if (r.method == "DELETE" && r.path.rfind("/api/files/", 0) == 0) { chat.remove_file(r.path.substr(11)); return reply(s, 200, "application/json", "{}"); }
        if (post && r.path.rfind("/api/chats/", 0) == 0) { chat.rename(r.path.substr(11), Json::parse(r.body).str("title")); return reply(s, 200, "application/json", "{}"); }
        if (post && r.path == "/api/answer-now") { chat.hurry(Json::parse(r.body).str("chat")); return reply(s, 200, "application/json", "{}"); }
        if (post && r.path == "/api/stop") { chat.stop(Json::parse(r.body).str("chat")); return reply(s, 200, "application/json", "{}"); }
        if (post && r.path == "/api/send") { const Json q = Json::parse(r.body); const auto a = chat.ask(q); return follow(a ? a->id : q.str("chat"), a); }
        reply(s, 404, "text/plain", "not found");
    } catch (const std::exception& e) { reply(s, 400, "application/json", Json::object({{"error", e.what()}}).dump()); }
}
}  // namespace

void serve(ChatEngine& chat, Monitor& monitor, int port, bool guided) {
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
    int others = guided ? 20 : 0; bool bound; while (!(bound = !::bind(l, (sockaddr*)&a, sizeof a)) && others-- > 0) a.sin_port = htons((uint16_t)++port);
    if (!bound || ::listen(l, 16)) { close_sock(l); throw std::runtime_error("port " + std::to_string(port) + " is in use; choose another with --port"); }
    const std::string url = "http://127.0.0.1:" + std::to_string(port);
    if (guided) std::printf("\n準備ができました。ブラウザの画面でお使いください。\n  画面が開かないときは、ブラウザに次のアドレスを入力してください: %s\n  終わるときは、この窓を閉じてください。\n", url.c_str()); else std::printf("ブラウザで開いてください: %s\n", url.c_str());
    std::fflush(stdout); if (guided) open_browser(url);
    std::thread([&chat] { chat.work(); }).detach();
    for (;;) {
        Sock s = own(::accept(l, nullptr, nullptr)); if (s == (Sock)-1) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); continue; }  // too many are open
        ::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&on, sizeof on);
        for (int way : {SO_RCVTIMEO, SO_SNDTIMEO}) ::setsockopt(s, SOL_SOCKET, way, (const char*)&patience, sizeof patience);
        try { std::thread([s, &chat, &monitor, port] { try { handle(s, chat, monitor, port); } catch (...) {} close_sock(s); }).detach(); } catch (const std::system_error&) { close_sock(s); }
    }
}
}  // namespace mk
