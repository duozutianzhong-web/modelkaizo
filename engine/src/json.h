// Small JSON value: enough for the chat files and the local web API.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace mk {

struct Json {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    bool b = false; double n = 0; std::string s;
    std::vector<Json> a; std::vector<std::pair<std::string, Json>> o;

    Json() = default;
    Json(bool v) : type(Bool), b(v) {}
    Json(double v) : type(Number), n(v) {}
    Json(int v) : type(Number), n(v) {}
    Json(int64_t v) : type(Number), n((double)v) {}
    Json(const char* v) : type(String), s(v) {}
    Json(std::string v) : type(String), s(std::move(v)) {}
    static Json array() { Json j; j.type = Array; return j; }
    static Json object(std::vector<std::pair<std::string, Json>> v = {}) { Json j; j.type = Object; j.o = std::move(v); return j; }

    const Json* find(const std::string& k) const { for (auto& e : o) if (e.first == k) return &e.second; return nullptr; }
    void set(const std::string& k, Json v) { for (auto& e : o) if (e.first == k) { e.second = std::move(v); return; } o.emplace_back(k, std::move(v)); }
    std::string str(const std::string& k, const std::string& d = "") const { auto* j = find(k); return j && j->type == String ? j->s : d; }
    double num(const std::string& k, double d = 0) const { auto* j = find(k); return j && j->type == Number ? j->n : d; }
    std::string dump() const;
    static Json parse(const std::string& text);  // throws on malformed input
};

}  // namespace mk
