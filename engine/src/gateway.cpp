#include "gateway.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>

#include "platform.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using Sock = SOCKET;
static void close_sock(Sock s) { closesocket(s); }
static bool waits() { return WSAGetLastError() == WSAEWOULDBLOCK; }
static void at_once(Sock s, bool on) { u_long v = on; ioctlsocket(s, FIONBIO, &v); }
static int look(WSAPOLLFD* p, int ms) { return WSAPoll(p, 1, ms); }
using Look = WSAPOLLFD;
#define MSG_NOSIGNAL 0
#define SHUT_WR SD_SEND
#define SHUT_RDWR SD_BOTH
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
using Sock = int;
static void close_sock(Sock s) { ::close(s); }
static bool waits() { return errno == EINPROGRESS; }
static void at_once(Sock s, bool on) { const int f = ::fcntl(s, F_GETFL); ::fcntl(s, F_SETFL, on ? f | O_NONBLOCK : f & ~O_NONBLOCK); }
static int look(pollfd* p, int ms) { return ::poll(p, 1, ms); }
using Look = pollfd;
#endif

namespace mk {
namespace {
constexpr Sock kNone = Sock(-1); constexpr int kLines = 64; constexpr int64_t kWindow = 256 << 10;
std::string four(uint32_t v) { return {char(v), char(v >> 8), char(v >> 16), char(v >> 24)}; }
uint32_t number(std::string_view b, size_t at) { uint32_t v = 0; for (size_t i = 4; i--;) v = v << 8 | (unsigned char)b[at + i]; return v; }
Sock own(Sock s) {
#ifdef _WIN32
    if (s != kNone) SetHandleInformation((HANDLE)s, HANDLE_FLAG_INHERIT, 0);
#else
    if (s != kNone) ::fcntl(s, F_SETFD, FD_CLOEXEC);
#endif
    return s;
}
}  // namespace

void start_network() {
#ifdef _WIN32
    static const int bad = [] { WSADATA w; return WSAStartup(MAKEWORD(2, 2), &w); }(); if (bad) throw std::runtime_error("cannot start networking");
#endif
}
bool outer(uint32_t a) {
    static const struct { uint32_t from; int bits; } not_these[] = {{0x00000000, 8}, {0x0a000000, 8}, {0x64400000, 10}, {0x7f000000, 8}, {0xa9fe0000, 16}, {0xac100000, 12}, {0xc0000000, 24}, {0xc0000200, 24}, {0xc0586300, 24},
        {0xc0a80000, 16}, {0xc6120000, 15}, {0xc6336400, 24}, {0xcb007100, 24}, {0xe0000000, 4}, {0xf0000000, 4}};
    return std::none_of(std::begin(not_these), std::end(not_these), [&](auto& n) { return (a ^ n.from) >> (32 - n.bits) == 0; });
}
bool allowed(const WorkshopRules& r, const std::string& name, int port) {
    if (r.net == WorkshopRules::None) return false;
    const auto below = [&](const std::string& host) { return name == host || (name.size() > host.size() && name.ends_with(host) && name[name.size() - host.size() - 1] == '.'); };
    const bool usual = port == 80 || port == 443 || (r.net == WorkshopRules::All && (port == 22 || port == 9418)); if (r.net == WorkshopRules::All && usual) return true;
    return std::any_of(r.hosts.begin(), r.hosts.end(), [&](const std::string& h) { const size_t c = h.find(':'); return below(h.substr(0, c)) && (c == std::string::npos ? usual : port == std::atoi(h.c_str() + c + 1)); });
}
std::string ports_of(const WorkshopRules& r) {
    std::set<int> p; for (auto& h : r.hosts) if (const size_t c = h.find(':'); c != std::string::npos) p.insert(std::atoi(h.c_str() + c + 1));
    std::string s; for (int x : p) if (x != 80 && x != 443 && x != 22 && x != 9418) s += " " + std::to_string(x);
    return s;
}

// Its threads hold on to it and to `send`, so that none of them has to be waited for: looking up a name can take the system half a minute.
struct Gateway::Line : std::enable_shared_from_this<Gateway::Line> {
    uint32_t id; Send send; Sock s = kNone; std::mutex m; std::condition_variable news; std::deque<std::string> out; bool last = false, over = false; int64_t credit = kWindow;
    Line(uint32_t i, Send f) : id(i), send(std::move(f)) {}
    ~Line() { if (s != kNone) close_sock(s); }
    void end() { std::lock_guard l(m); over = true; if (s != kNone) ::shutdown(s, SHUT_RDWR); news.notify_all(); }
    bool connect(const std::string& name, int port) {
        addrinfo want{}, *all = nullptr; want.ai_family = AF_INET; want.ai_socktype = SOCK_STREAM; if (::getaddrinfo(name.c_str(), std::to_string(port).c_str(), &want, &all)) return false;
        const std::unique_ptr<addrinfo, void (*)(addrinfo*)> hold(all, [](addrinfo* a) { ::freeaddrinfo(a); });
        for (const addrinfo* a = all; a; a = a->ai_next) {
            sockaddr_in to{}; if (a->ai_family != AF_INET || a->ai_addrlen != sizeof to) continue;
            std::memcpy(&to, a->ai_addr, sizeof to); if (!outer(ntohl(to.sin_addr.s_addr))) continue;
            { const Sock u = own(::socket(AF_INET, SOCK_DGRAM, 0)); sockaddr_in me{}; socklen_t n = sizeof me; const bool mine = u == kNone || ::connect(u, (sockaddr*)&to, sizeof to) || ::getsockname(u, (sockaddr*)&me, &n) || me.sin_addr.s_addr == to.sin_addr.s_addr; if (u != kNone) close_sock(u); if (mine) continue; }  // sends nothing; only shows whether this PC has that address itself
            const Sock c = own(::socket(AF_INET, SOCK_STREAM, 0)); if (c == kNone) return false;
            at_once(c, true); bool up = !::connect(c, (sockaddr*)&to, sizeof to);
            if (!up && waits()) for (const double until = now_s() + 15; now_s() < until;) {
                { std::lock_guard l(m); if (over) break; }
                Look p{}; p.fd = c; p.events = POLLOUT; if (look(&p, 100) > 0) { int bad = 1; socklen_t n = sizeof bad; up = !::getsockopt(c, SOL_SOCKET, SO_ERROR, (char*)&bad, &n) && !bad; break; }
            }
            if (!up) { close_sock(c); std::lock_guard l(m); if (over) return false; continue; }
            at_once(c, false); std::lock_guard l(m); s = c; return !over;
        }
        return false;
    }
    void there() {  // from the guest out
        for (;;) {
            std::string b; { std::unique_lock l(m); news.wait(l, [&] { return over || last || !out.empty(); }); if (over) return; if (out.empty()) { ::shutdown(s, SHUT_WR); return; } b = std::move(out.front()); out.pop_front(); }
            for (size_t i = 0; i < b.size();) { const auto n = ::send(s, b.data() + i, int(b.size() - i), MSG_NOSIGNAL); if (n <= 0) { gone(); return; } i += size_t(n); }
            send('W', four(id) + four(uint32_t(b.size())));
        }
    }
    void back() {
        std::string b(32768, 0);
        for (;;) {
            { std::unique_lock l(m); news.wait(l, [&] { return over || credit > 0; }); if (over) return; }
            const auto n = ::recv(s, b.data(), int(b.size()), 0); if (n < 0) { gone(); return; }
            { std::lock_guard l(m); if (over) return; credit -= n; }
            if (!n) { send('X', four(id)); return; }
            send('B', four(id) + b.substr(0, size_t(n)));
        }
    }
    void gone() { { std::lock_guard l(m); if (over) return; } end(); send('Z', four(id)); }
};
Gateway::~Gateway() { for (auto& l : lines_) l.second->end(); }
bool Gateway::take(char kind, std::string_view b) {
    if (kind != 'U' && kind != 'B' && kind != 'X' && kind != 'Z' && kind != 'W') return false;
    if (b.size() < 4) return true;
    const uint32_t id = number(b, 0);
    if (kind == 'U') {
        const std::string name(b.size() > 6 ? b.substr(6) : ""); const int port = b.size() > 6 ? (unsigned char)b[4] | (unsigned char)b[5] << 8 : 0;
        if (lines_.size() >= size_t(kLines) || lines_.count(id) || !allowed(rules_, name, port)) { send_('Y', four(id) + '\0'); return true; }
        const auto l = lines_[id] = std::make_shared<Line>(id, send_);
        std::thread([l, name, port] {
            const bool up = l->connect(name, port); { std::lock_guard k(l->m); if (l->over) return; }
            l->send('Y', four(l->id) + char(up)); if (!up) return;
            std::thread([l] { l->there(); }).detach(); l->back();
        }).detach();
        return true;
    }
    const auto i = lines_.find(id); if (i == lines_.end()) return true;
    Line& l = *i->second;
    if (kind == 'Z') { l.end(); lines_.erase(i); return true; }
    std::lock_guard k(l.m); if (kind == 'B') l.out.emplace_back(b.substr(4)); else if (kind == 'X') l.last = true; else if (b.size() >= 8) l.credit += number(b, 4);
    l.news.notify_all(); return true;
}

}  // namespace mk
