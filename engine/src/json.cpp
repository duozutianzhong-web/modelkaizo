#include "json.h"

#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <stdexcept>

namespace mk {
namespace {
void quote(const std::string& s, std::string& r) {
    r += '"';
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { r += '\\'; r += (char)c; }
        else if (c == '\n') r += "\\n";
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); r += b; }
        else r += (char)c;
    }
    r += '"';
}
void put(const Json& j, std::string& r) {
    switch (j.type) {
        case Json::Null: r += "null"; break;
        case Json::Bool: r += j.b ? "true" : "false"; break;
        case Json::Number: { char b[40]; std::snprintf(b, sizeof b, j.n == std::floor(j.n) && std::fabs(j.n) < 1e15 ? "%.0f" : "%.10g", std::isfinite(j.n) ? j.n : 0); r += b; break; }
        case Json::String: quote(j.s, r); break;
        case Json::Array: r += '['; for (size_t i = 0; i < j.a.size(); i++) { if (i) r += ','; put(j.a[i], r); } r += ']'; break;
        case Json::Object: r += '{'; for (size_t i = 0; i < j.o.size(); i++) { if (i) r += ','; quote(j.o[i].first, r); r += ':'; put(j.o[i].second, r); } r += '}'; break;
    }
}
struct Parser {
    const std::string& t; size_t p = 0;
    [[noreturn]] void bad() { throw std::runtime_error("malformed JSON"); }
    void ws() { while (p < t.size() && (t[p] == ' ' || t[p] == '\t' || t[p] == '\n' || t[p] == '\r')) p++; }
    bool eat(char c) { ws(); if (p < t.size() && t[p] == c) { p++; return true; } return false; }
    void word(const char* w) { for (; *w; w++) if (p >= t.size() || t[p++] != *w) bad(); }
    unsigned hex4() { unsigned v = 0; for (int i = 0; i < 4; i++) { if (p >= t.size()) bad(); char c = t[p++]; v = v * 16 + (c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : (bad(), 0)); } return v; }
    std::string string() {
        std::string r; if (!eat('"')) bad();
        for (;;) {
            if (p >= t.size()) bad();
            char c = t[p++]; if (c == '"') return r;
            if (c != '\\') { r += c; continue; }
            if (p >= t.size()) bad();
            switch (c = t[p++]) {
                case 'n': r += '\n'; break; case 't': r += '\t'; break; case 'r': r += '\r'; break; case 'b': r += '\b'; break; case 'f': r += '\f'; break;
                case '"': case '\\': case '/': r += c; break;
                case 'u': {
                    unsigned u = hex4(); if (u >= 0xD800 && u < 0xDC00 && p + 1 < t.size() && t[p] == '\\' && t[p + 1] == 'u') { p += 2; unsigned l = hex4(); u = l >= 0xDC00 && l < 0xE000 ? 0x10000 + ((u - 0xD800) << 10) + (l - 0xDC00) : 0xFFFD; }
                    if (u >= 0xD800 && u < 0xE000) u = 0xFFFD;
                    if (u < 0x80) r += (char)u; else if (u < 0x800) { r += char(0xC0 | u >> 6); r += char(0x80 | (u & 63)); }
                    else if (u < 0x10000) { r += char(0xE0 | u >> 12); r += char(0x80 | (u >> 6 & 63)); r += char(0x80 | (u & 63)); }
                    else { r += char(0xF0 | u >> 18); r += char(0x80 | (u >> 12 & 63)); r += char(0x80 | (u >> 6 & 63)); r += char(0x80 | (u & 63)); }
                    break;
                }
                default: bad();
            }
        }
    }
    Json value(int depth) {
        ws(); if (p >= t.size() || depth > 64) bad();
        const char c = t[p];
        if (c == '"') return Json(string());
        if (c == '{') { p++; Json j = Json::object(); if (eat('}')) return j; do { ws(); std::string k = string(); if (!eat(':')) bad(); j.o.emplace_back(std::move(k), value(depth + 1)); } while (eat(',')); if (!eat('}')) bad(); return j; }
        if (c == '[') { p++; Json j = Json::array(); if (eat(']')) return j; do j.a.push_back(value(depth + 1)); while (eat(',')); if (!eat(']')) bad(); return j; }
        if (c == 't') { word("true"); return Json(true); }
        if (c == 'f') { word("false"); return Json(false); }
        if (c == 'n') { word("null"); return Json(); }
        double v = 0; const auto [e, error] = std::from_chars(t.data() + p, t.data() + t.size(), v); if ((c != '-' && (c < '0' || c > '9')) || error != std::errc() || !std::isfinite(v)) bad();
        p = size_t(e - t.data()); return Json(v);
    }
};
}  // namespace
std::string Json::dump() const { std::string r; put(*this, r); return r; }
Json Json::parse(const std::string& text) { Parser q{text}; Json j = q.value(0); q.ws(); if (q.p != text.size()) q.bad(); return j; }
}  // namespace mk
