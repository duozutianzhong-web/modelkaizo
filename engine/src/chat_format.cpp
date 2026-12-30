#include "chat_format.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <random>
#include <stdexcept>

#include "json.h"
#include "pack.h"
#include "tokenizer.h"

namespace mk {
namespace {
using Pieces = ChatFormat::Pieces;
// A place for the date, which is written when a conversation begins: the program may run for days.
constexpr char kDate = 1;
std::string today(const std::string& how, bool yesterday = false) { return kDate + std::string(yesterday ? "-" : "+") + how + kDate; }
std::string with_dates(std::string s, std::time_t now) {
    for (size_t a = 0, e; (a = s.find(kDate, a)) != std::string::npos && (e = s.find(kDate, a + 1)) != std::string::npos;) {
        const std::time_t t = now - (s[a + 1] == '-' ? 86400 : 0); std::tm l{};
#ifdef _WIN32
        localtime_s(&l, &t);
#else
        localtime_r(&t, &l);
#endif
        char b[64]; const size_t n = std::strftime(b, sizeof b, s.substr(a + 2, e - a - 2).c_str(), &l); s.replace(a, e + 1 - a, b, n); a += n;
    }
    return s;
}

// The string expression starting at `p`: quoted pieces joined by + or ~, where the current date may be one of them. Returns whether all of it could be read.
bool literal(const std::string& s, size_t& p, std::string& out) {
    out.clear(); auto skip = [&] { while (p < s.size() && std::string_view(" \t\r\n").find(s[p]) != std::string_view::npos) p++; };
    for (;;) {
        skip(); if (p >= s.size()) return false;
        if (s.compare(p, 12, "strftime_now") == 0) { const size_t a = s.find_first_of("'\"", p), b = a == std::string::npos ? a : s.find(s[a], a + 1); if (b == std::string::npos) return false; out += today(s.substr(a + 1, b - a - 1)); p = s.find(')', b); if (p == std::string::npos) return false; p++; }
        else if (s[p] == '"' || s[p] == '\'') {
            const char q = s[p++]; for (; p < s.size() && s[p] != q; p++) { if (s[p] != '\\' || p + 1 >= s.size()) { out += s[p]; continue; } const char c = s[++p]; out += c == 'n' ? '\n' : c == 't' ? '\t' : c; }
            if (p++ >= s.size()) return false;
        } else if (const bool now = s.compare(p, 5, "today") == 0; now || s.compare(p, 9, "yesterday") == 0) { out += today("%Y-%m-%d", !now); while (p < s.size() && (std::isalnum((unsigned char)s[p]) || s[p] == '_')) p++; }
        else return false;
        skip(); if (p < s.size() && (s[p] == '+' || s[p] == '~')) p++; else return p < s.size() && (s[p] == '-' || s[p] == '%' || s[p] == '}');
    }
}
// What a template can write: the strings in its expressions and the text around them.
std::vector<std::string> texts(const std::string& t) {
    std::vector<std::string> r; bool joined = false;  // the tag before takes away the space that follows
    for (size_t p = 0; p < t.size();) {
        size_t b = p; do b = t.find('{', b); while (b != std::string::npos && b + 1 < t.size() && t[b + 1] != '{' && t[b + 1] != '%' && t[b + 1] != '#' && ++b); if (b == std::string::npos || b + 1 >= t.size()) b = t.size();
        std::string s = t.substr(p, b - p); if (joined) s.erase(0, s.find_first_not_of(" \t\r\n")); if (b + 2 < t.size() && t[b + 2] == '-') s.erase(s.find_last_not_of(" \t\r\n") + 1); if (!s.empty()) r.push_back(s);
        if (b == t.size()) break;
        const std::string end = t[b + 1] == '{' ? "}}" : t[b + 1] == '%' ? "%}" : "#}"; p = b + 2; if (end == "#}") { p = t.find(end, p); if (p == std::string::npos) break; joined = t[p - 1] == '-'; p += 2; continue; }
        while (p < t.size() && t.compare(p, 2, end) != 0) if (t[p] == '"' || t[p] == '\'') { literal(t, p, s); r.push_back(s); } else p++;
        joined = t[p - 1] == '-'; p += 2;
    }
    return r;
}
std::string trimmed(const std::string& s) { const char* w = " \t\r\n"; const size_t a = s.find_first_not_of(w); return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(w) + 1 - a); }
bool starts(const std::string& s, const std::string& a, size_t at = 0) { return s.compare(at, a.size(), a) == 0; }

std::string written(const Json& j, const ChatFormat& f, int depth = 1) {
    std::string r; const std::string in = f.indent ? "\n" + std::string(depth * f.indent, ' ') : "", out = f.indent ? "\n" + std::string((depth - 1) * f.indent, ' ') : "", comma = f.indent ? "," : f.comma;
    if (j.type == Json::Object) { for (auto& [k, v] : j.o) r += (r.empty() ? "" : comma) + in + f.quote + k + f.quote + f.colon + written(v, f, depth + 1); return "{" + r + out + "}"; }
    if (j.type == Json::Array) { for (auto& v : j.a) r += (r.empty() ? "" : comma) + in + written(v, f, depth + 1); return "[" + r + out + "]"; }
    r = j.dump(); if (f.quote != '"') r.front() = r.back() = f.quote;
    return r;
}
// Puts values in place of %x. What stands around them is layout, they are not.
void fill(Pieces& p, const std::string& t, const std::map<char, std::string>& values) {
    size_t from = 0;
    for (size_t i = 0; i + 1 < t.size(); i++) if (t[i] == '%') if (auto v = values.find(t[i + 1]); v != values.end()) { p.push_back({true, t.substr(from, i - from)}); p.push_back({false, v->second}); from = ++i + 1; }
    p.push_back({true, t.substr(from)});
}
void append(Pieces& p, const Pieces& q) { p.insert(p.end(), q.begin(), q.end()); }
std::string flat(const Pieces& p) { std::string r; for (auto& x : p) r += x.second; return r; }
// How several families begin the list of functions.
const std::string kTools = "# Tools\n\nYou may call one or more functions to assist with the user query.\n\nYou are provided with function signatures within <tools></tools> XML tags:\n<tools>";
std::string number_of(int n, int digits) { const std::string s = std::to_string(n); return std::string(std::max(0, digits - (int)s.size()), '0') + s; }
// The first mark in a part of the layout: <...> or [...].
std::string mark_in(const std::string& s) { const size_t a = s.find_first_of("<["), e = a == std::string::npos ? a : s.find(s[a] == '<' ? '>' : ']', a); return e == std::string::npos ? "" : s.substr(a, e + 1 - a); }
}  // namespace

ChatFormat ChatFormat::detect(const std::string& arch, const std::string& t, const std::string& bos, const std::string& eos, bool add_bos) {
    ChatFormat f; auto has = [&](std::string_view s) { return t.find(s) != std::string::npos; };
    if (add_bos || has("bos_token") || (!bos.empty() && has(bos + "'"))) f.begin = bos;
    auto system = [&](System where, const std::string& a, const std::string& b) { f.has_system = where; f.system_a = a; f.system_b = b; };
    auto around = [&](const std::string& a, const std::string& mid, const std::string& b, const std::string& bot = "assistant") { f.user_a = a + "user" + mid; f.reply_a = a + bot + mid; f.user_b = f.reply_b = b; system(ANYWHERE, a + "system" + mid, b); };
    auto tells = [&](const std::string& s) { f.system[0] = f.system[1] = s; };
    // Ends of lines are either written as \n or typed.
    auto line_after = [&](const std::string& s) { return has(s + "\\n") || has(s + "\n") || has(s + "\r\n"); };
    const size_t g = t.rfind("add_generation_prompt"); const std::string tail = g == std::string::npos ? "" : t.substr(g); auto ends = [&](std::string_view s) { return tail.find(s) != std::string::npos; };
    const auto all = texts(t); auto text = [&](const std::string& from, const std::string& until = "") -> std::string {
        for (auto& s : all) if (const size_t a = s.find(from); a != std::string::npos) return s.substr(a, until.empty() ? std::string::npos : std::max(s.rfind(until), a) - a);
        return "";
    };
    auto run = [&](const std::string& from, const std::string& to) { std::string r; bool in = false; for (auto& s : all) if (in = in || starts(s, from); in) { r += s; if (starts(s, to)) break; } return r; };  // several of them
    auto number = [&](const std::string& key) { size_t p = t.find(key + ": "); std::string r; if (p != std::string::npos) for (p += key.size() + 2; p < t.size() && std::isdigit((unsigned char)t[p]); p++) r += t[p]; return r; };
    auto system_literal = [&] {
        for (const char* k : {"set default_system_message", "set g4_default_system_message", "set system_message"}) for (size_t p = 0; (p = t.find(k, p)) != std::string::npos; p++) {
            size_t e = p + std::string_view(k).size(); while (e < t.size() && t[e] == ' ') e++;
            if (std::string s; e < t.size() && t[e] == '=' && literal(t, ++e, s) && !s.empty()) { tells(s); return; }
        }
    };
    auto after = [&](std::string_view before) { std::string s; size_t p = t.find(before); if (p != std::string::npos && (p = t.find_first_of("'\"", p + before.size())) != std::string::npos) literal(t, p, s); return s; };  // the string that follows
    f.trim = has("['content']|trim") || has("['content'] | trim") || has("content, true)|trim") || has("content.strip()") || has("content'].strip()");
    f.thought_a = "<think>\n"; f.thought_b = "\n</think>\n\n";
    auto json_calls = [&](const std::string& mark, const std::string& a, const std::string& arguments, const std::string& b) { f.call_mark = mark; f.call_a = a; f.name_a = "{\"name\": \""; f.name_b = "\", \"" + arguments + "\": "; f.call_b = b; };
    auto tagged_calls = [&] { f.call_mark = "<tool_call>"; f.call_a = "<tool_call>\n"; f.name_a = "<function="; f.name_b = ">\n"; f.key_a = "<parameter="; f.key_b = ">\n"; f.value_b = "\n</parameter>\n"; f.call_b = "</function>\n</tool_call>"; };
    auto hermes = [&] {
        json_calls("<tool_call>", "<tool_call>\n", "arguments", "}\n</tool_call>"); f.list_at = AFTER; f.item = "\n%j";
        f.list_a = kTools;
        f.list_b = "\n</tools>\n\nFor each function call, return a json object with function name and arguments within <tool_call></tool_call> XML tags:\n<tool_call>\n{\"name\": <function-name>, \"arguments\": <args-json-object>}\n</tool_call>";
        f.result_a = f.user_a + "<tool_response>\n"; f.result_b = "\n</tool_response>" + f.user_b;
    };

    if (arch == "qwen4exp") {
        around("<|im_start|>", "\n", "<|im_end|>\n"); f.thinking = LEVELS; f.think_on = f.thought_a = "<think>"; f.think_off = "<think></think>"; f.thought_b = "</think>"; f.trim = false; f.cut = true;
        f.opening[0] = f.opening[1] = "%e"; for (const char* e : {"off", "low", "high", "xhigh"}) f.efforts.push_back(std::string("Reasoning effort is set to ") + e + ".");
        // Its own encoder writes the effort and the functions in a message before what is told: apart = 1, list_at = AFTER.
        // When to search was measured with everything in one message: see tests/search_layouts.cpp.
        tagged_calls(); f.list_at = BEFORE; f.item = "%j\n"; f.result_a = "<|im_start|>tool\n"; f.result_b = "\n<|im_end|>\n";
        f.list_a = kTools + "\n";
        f.list_b = "</tools>\n\nIf you choose to call a function, use exactly this format:\n<tool_call>\n<function={function-name}>\n<parameter={parameter-name}>\n{parameter-value}\n</parameter>\n</function>\n</tool_call>";
    } else if (has("<|start|>") && has("<|channel|>")) {
        f.begin += "<|start|>system<|message|>" + after("set model_identity =") + "\nKnowledge cutoff: 2024-06\nCurrent date: " + today("%Y-%m-%d") + "\n\n%e\n\n# Valid channels: analysis, commentary, final. Channel must be included for every message.%c<|end|>";
        f.dated = true; f.call_hint = "\nCalls to these tools must go to the commentary channel: 'functions'."; system(FIRST, "<|start|>developer<|message|>", "<|end|>"); f.told_a = "# Instructions\n\n"; f.told_b = "\n\n";
        f.user_a = "<|start|>user<|message|>"; f.reply_a = "<|start|>assistant"; f.user_b = f.reply_b = "<|end|>"; f.stops = {"<|return|>", "<|call|>"}; f.heading = "<|message|>";
        f.thinking = LEVELS; for (const char* e : {"low", "low", "medium", "high"}) f.efforts.push_back(std::string("Reasoning: ") + e);
        f.think_off = "<|channel|>final<|message|>"; f.thought_a = "<|channel|>analysis<|message|>"; f.thought_b = "<|end|>";
        f.list_at = AFTER; f.list_a = "# Tools\n\n## functions\n\nnamespace functions {\n\n"; f.item = "// %d\ntype %n = (_: {\n"; f.arg = "// %d\n%n: string,\n"; f.item_b = "}) => any;\n\n"; f.list_b = "} // namespace functions";
        f.name_a = " to=functions."; f.name_b = "<|channel|>commentary json<|message|>"; f.call_end = "<|call|>"; f.call_alone = true; f.result_a = "<|start|>functions.%n to=assistant<|channel|>commentary<|message|>"; f.result_b = "<|end|>"; f.quoted = true;
    } else if (has("<|start|>assistant to=self<|message|>")) {
        around("<|start|>", "<|message|>", "<|eot|>"); f.begin = bos; f.reply_a = "<|start|>assistant"; f.heading = "<|message|>"; f.thought_a = " to=self<|message|>"; f.thought_b = "<|eom|>"; f.think_off = " to=user<|message|>"; f.thinking = LEVELS; f.dated = true;
        const std::string date = "Current date: " + today("%Y-%m-%d") + ".", who = after("set sys = namespace(parts=["); const bool newer = !who.empty(); for (const char* e : {"low", "low", "high", "xhigh"}) f.efforts.push_back("Reasoning strength: " + (newer ? number(std::string("'") + e + "'") : e) + ".");
        if (!newer) {
            std::string self = text(f.system_a + "You are "); self.erase(0, f.system_a.size()); f.has_system = FIRST; tells(self + "\nKnowledge cutoff: " + after("and knowledge_cutoff else") + ".\n" + date); f.told_b = "\n\n%e\n\n"; f.closing[0] = f.closing[1] = "# Valid recipients: \"self\", \"user\".";
        } else {
            f.opening[0] = f.opening[1] = who + "\n\nKnowledge cutoff: " + after("cutoff_date | default(") + ".\n\n" + date + "\n\n"; f.told_b = "\n\n"; const std::string name = "- \"tool\" or ", user = "- \"user\": ", more = text("- \"commentary\": ");
            f.closing[0] = "%e\n\n" + text("Use the appropriate recipient") + text("- \"self\": ") + more; f.closing[1] = f.closing[0] + text(name); for (int k : {0, 1}) f.closing[k] += text(user) + "\n# Valid recipients: \"self\", \"commentary\", " + (k ? "\"[func_name] (e.g., %n)\", " : "") + "\"user\".";
            f.list_at = AFTER; f.closed = true; f.list_a = run("In this environment you have access", "Here are the functions available") + "// Tool metadata\n{\"name\": \"\", \"description\": \"\"}\n// Function schemas"; f.item = "\n%f"; f.list_b = "\n\n" + run("Here are examples of how to call", "You can only invoke one tool call") + "\n\n";
            f.name_a = " to="; f.name_b = "<|message|><atem:function_calls>\n<atem:invoke name=\"%n\">\n"; f.key_a = "<atem:parameter name=\""; f.key_b = "\">"; f.value_b = "</atem:parameter>\n"; f.call_b = "</atem:invoke>\n</atem:function_calls>"; f.call_alone = true;
            f.result_a = "<|start|>tool %n<|message|><tool_output name=\"%n\">\n"; f.result_b = "\n</tool_output><|eot|>";
        }
    } else if (has("<|im_middle|>")) {
        f.user_a = "<|im_user|>user<|im_middle|>"; f.reply_a = "<|im_assistant|>assistant<|im_middle|>"; f.user_b = f.reply_b = "<|im_end|>"; system(ANYWHERE, "<|im_system|>system<|im_middle|>", "<|im_end|>"); tells(text("You are ", "<|im_end|>")); f.begin.clear();
        if (has("</think>")) { f.thinking = SWITCH; f.think_off = "<think></think>"; f.thought_a = "<think>"; f.thought_b = "</think>"; }
        if (has("<|tool_calls_section_begin|>")) {
            f.list_at = ABOVE; f.list_a = "<|im_system|>tool_declare<|im_middle|>["; f.item = "%j"; f.between = ","; f.list_b = "]<|im_end|>"; f.comma = ","; f.colon = ":";
            f.call_mark = f.call_a = "<|tool_calls_section_begin|>"; f.name_a = "<|tool_call_begin|>functions."; f.name_b = ":%i<|tool_call_argument_begin|>"; f.call_b = "<|tool_call_end|><|tool_calls_section_end|>"; f.result_a = "<|im_system|>%n<|im_middle|>## Return of functions.%n:%i\n"; f.result_b = "<|im_end|>";
        }
    } else if (has("<|im_start|>")) {
        const bool lines = !has("<|im_sep|>"); around("<|im_start|>", lines ? "\n" : "<|im_sep|>", lines ? "<|im_end|>\n" : "<|im_end|>");
        if (has("%}{{ system_message }}{%")) system(FIRST, "", "");
        for (const std::string a = "<|im_start|>system\n"; const std::string& s : all) if (starts(s, a) && f.system[0].empty()) if (const size_t e = s.find("<|im_end|>"); e != std::string::npos) tells(s.substr(a.size(), e - a.size()));
        if (has("</think>")) {
            f.thinking = SWITCH; f.think_off = "<think>\n\n</think>\n\n"; if (!ends("</think>\\n\\n") && ends("</think>\\n")) f.think_off.pop_back();
            std::string rest = tail; for (size_t p; (p = rest.find("<think>\\n\\n</think>")) != std::string::npos;) rest.erase(p, 19);
            if (rest.find("<think>\\n") != std::string::npos) f.think_on = "<think>\n";
            else if (has("<|tool_call_start|>") && has("preserve_thinking") && !has("enable_thinking")) { f.thinking = ALWAYS; f.think_off = "<think>I can answer this directly, in the language of the question.</think>"; }  // an empty thought it does not take for one, and thinks in its answer
        }
        if (has("## Metadata")) {
            f.has_system = FIRST; f.dated = has("Today Date: "); f.told_b = "\n\n"; size_t k = 0;
            for (const char* mode : {"/no_think", "/think"}) f.opening[k++] = "## Metadata\n\nKnowledge Cutoff Date: June 2025\n" + (f.dated ? "Today Date: " + today("%d %B %Y") + "\n" : "") + "Reasoning Mode: " + mode + "\n\n## Custom Instructions\n\n";
            k = 1; for (const std::string& s : all) if (starts(s, "You are a helpful AI assistant named SmolLM") && k < 2) { f.system[k] = trimmed(s); k = k ? 0 : 2; }
        }
        if (has("<parameter=") && has("</function>")) {
            tagged_calls(); f.result_a = f.user_a + "<tool_response>\n"; f.result_b = "\n</tool_response>" + std::string(has("</tool_response>\\n") || has("</tool_response>\n<") ? "\n" : "") + f.user_b; f.list_a = text("# Tools\n"); f.list_b = "\n</tools>" + text("\n\nIf you choose to call", "<|im_end|>"); if (f.list_a.find("<tools>") == std::string::npos) f.list_a += "<tools>";
            if (has("<name>")) { f.list_at = AFTER; f.item = "\n<function>\n<name>%n</name>\n<description>%d</description>\n<parameters>"; f.arg = "\n<parameter>\n<name>%n</name>\n<type>string</type>\n<description>%d</description>\n</parameter>"; f.item_b = "\n<required>%r</required>\n</parameters>\n</function>"; }
            else { f.list_at = BEFORE; f.item = "\n%j"; f.has_system = has("System message must be at the beginning") ? FIRST : ANYWHERE; }
        } else if (!has("tools") || (has("<tool_call>") && has("\\\"arguments\\\": "))) {
            // Without functions in the template: most models of this layout know them all the same if they have the marks.
            hermes(); if (has("### Tools")) { f.list_a = "### Tools\n\n" + text("You may call one or more functions"); f.item = "%j\n"; f.list_b = text("</tools>\n\nFor each") + "\n\n"; f.quote = '\''; f.result_a = f.user_a; f.result_b = f.user_b; }
        }
    } else if (has("<|start_header_id|>") || has("<|header_start|>")) {
        const bool four = has("<|header_start|>"); around(four ? "<|header_start|>" : "<|start_header_id|>", four ? "<|header_end|>\n\n" : "<|end_header_id|>\n\n", four ? "<|eot|>" : "<|eot_id|>"); f.stops = {"<|eom_id|>", "<|eom|>", "<|end_of_text|>"}; if (four) f.trim = false;
        if (has("Cutting Knowledge Date: December 2023")) { f.dated = true; f.opening[0] = f.opening[1] = "%cCutting Knowledge Date: December 2023\nToday Date: " + today("%d %b %Y") + "\n\n"; }
        if (has("Given the following functions, please respond with a JSON")) {
            json_calls("", "", "parameters", "}"); f.call_hint = "Environment: ipython\n"; f.list_at = IN_QUESTION; f.indent = 4; f.item = "%j\n\n";
            f.list_a = "Given the following functions, please respond with a JSON for a function call with its proper arguments that best answers the given prompt.\n\nRespond in the format {\"name\": function name, \"parameters\": dictionary of argument name and its value}.Do not use variables.\n\n";
            f.result_a = "<|start_header_id|>ipython<|end_header_id|>\n\n"; f.result_b = "<|eot_id|>"; f.quoted = true;
        }
    } else if (has("<start_of_turn>")) around("<start_of_turn>", "\n", "<end_of_turn>\n", "model"), f.has_system = NONE;
    else if (has("<|turn>")) { around("<|turn>", "\n", "<turn|>\n", "model"); f.trim = true; f.thinking = SWITCH; f.opening[1] = "<|think|>\n"; f.thought_a = "<|channel>thought\n"; f.thought_b = "\n<channel|>"; if (ends("<|channel>thought\\n<channel|>")) f.think_off = "<|channel>thought\n<channel|>"; 
        if (has("<|tool_call>call:")) {
            f.list_at = AFTER; f.goes_on = true; f.around_text = "<|\"|>"; f.call_mark = f.call_a = "<|tool_call>"; f.name_a = "call:"; f.name_b = "{"; f.call_b = "<tool_call|>"; f.call_end = "<|tool_response>";
            f.result_a = "response:%n{value:<|\"|>"; f.result_b = "<|\"|>}<tool_response|>"; f.stops = {"<|tool_response>"};
        }
    }
    else if (has("[INST]")) {
        const bool spaced = has("' [INST] '") || has("\" [INST] \"") || has(" [INST] "), after = spaced || has("[INST] "), first = has("bos_token + '[INST]") || has("bos_token + \"[INST]");
        f.user_a = std::string(first ? bos : "") + (spaced ? " " : "") + "[INST]" + (after ? " " : ""); f.user_b = spaced || first ? " [/INST]" : "[/INST]"; f.reply_b = (first ? " " : "") + eos; if (first) f.begin.clear();
        if (after || first) f.lead = " ";
        if (has("[SYSTEM_PROMPT]")) { const std::string a = has("[SYSTEM_PROMPT] ") ? "[SYSTEM_PROMPT] " : "[SYSTEM_PROMPT]"; system(has("\"system\", ") || !has("[TOOL_CONTENT]") ? FIRST : ANYWHERE, a, "[/SYSTEM_PROMPT]"); system_literal(); }
        if (has("[THINK]")) { f.thinking = SWITCH; f.thought_a = "[THINK]"; f.thought_b = "[/THINK]"; if (f.system[0].find("[THINK]") != std::string::npos) { f.opening[1] = f.system[0]; tells(""); } }  // it thinks if told to
        if (has("[TOOL_CALLS]")) {
            const std::string s = has("[TOOL_CALLS] [") ? " " : ""; f.list_at = has("[TOOL_RESULTS]") && has("[SYSTEM_PROMPT]") && !has("[TOOL_CALLS][") ? BELOW : AT_QUESTION; f.list_a = "[AVAILABLE_TOOLS]" + s + "["; f.item = "%j"; f.between = ", "; f.list_b = "][/AVAILABLE_TOOLS]"; f.digits = 9;
            if (has("[ARGS]")) { f.call_mark = f.name_a = "[TOOL_CALLS]"; f.name_b = has("[CALL_ID]") ? "[CALL_ID]%i[ARGS]" : "[ARGS]"; } else { json_calls("[TOOL_CALLS]", "[TOOL_CALLS]" + s + "[", "arguments", ", \"id\": \"%i\"}]"); }
            if (has("\"content\": ")) { f.result_a = "[TOOL_RESULTS]" + s + "{\"content\": "; f.result_b = ", \"call_id\": \"%i\"}[/TOOL_RESULTS]"; f.quoted = true; } else { f.result_a = has("[TOOL_CONTENT]") ? "[TOOL_RESULTS]%i[TOOL_CONTENT]" : "[TOOL_RESULTS]"; f.result_b = "[/TOOL_RESULTS]"; }
        }
    } else if (has("[gMASK]") || has("<arg_key>")) {
        const std::string n = line_after("<|user|>") || line_after("metadata'] }}") ? "\n" : ""; const bool own = has("[gMASK]"); if (own) f.begin = "[gMASK]<sop>"; system(ANYWHERE, "<|system|>" + n, "");
        f.user_a = "<|user|>" + n; f.reply_a = "<|assistant|>"; f.stops = {"<|observation|>", "<|endoftext|>"}; f.trim = f.trim && !n.empty() && !has("/nothink"); f.thought_a = "<think>"; f.thought_b = "</think>";
        if (has("Reasoning Effort: ")) {
            f.thinking = LEVELS; f.think_on = "<think>"; f.think_off = "<think></think>"; f.trim = false; f.opening[0] = f.opening[1] = "%e"; f.apart = 1;
            for (const char* e : {"Low", "Low", "High", "Max"}) f.efforts.push_back(std::string("Reasoning Effort: ") + e);
        } else if (has("</think>")) { f.thinking = SWITCH; if (!own) f.think_off = "<think></think>"; else if (n.empty()) { f.think_on = "<think>"; f.think_off = "</think>"; } else { f.think_off = "\n<think></think>"; f.thought_a = "\n<think>"; f.user_off = has("/nothink") ? "/nothink" : ""; f.lead = "\n"; } }
        else if (ends("<|assistant|>\\n") || ends("<|assistant|>\n")) f.reply_a += "\n"; else f.lead = "\n";
        if (has("<arg_key>")) {
            f.list_at = own ? ABOVE : BELOW; f.list_a = "<|system|>\n" + kTools + (own ? "\n" : ""); f.item = !own ? "%f" : has("tool['function']") ? "%f\n" : "%j\n"; f.list_b = text("</tools>\n\nFor each function call, output"); f.result_a = "<|observation|>" + n + "<tool_response>" + n; f.result_b = n + "</tool_response>";
            f.call_a = n; f.call_mark = f.name_a = "<tool_call>"; f.name_b = n; f.key_a = "<arg_key>"; f.key_b = "</arg_key>" + n + "<arg_value>"; f.value_b = "</arg_value>" + n; f.call_b = "</tool_call>";
        }
    } else if (has("<|end|>") && has("<|assistant|>")) {
        const std::string n = line_after("<|user|>") || line_after("<|end|>") ? "\n" : ""; system(ANYWHERE, "<|system|>" + n, "<|end|>" + n); f.user_a = "<|user|>" + n; f.reply_a = "<|assistant|>" + n; f.user_b = f.reply_b = "<|end|>" + n; f.stops = {"<|endoftext|>"};
    } else if (has("<｜Assistant｜>")) {
        f.begin = "<｜begin▁of▁sentence｜>"; system(FIRST, "", ""); f.user_a = "<｜User｜>"; f.reply_a = "<｜Assistant｜>"; f.reply_b = "<｜end▁of▁sentence｜>";
        if (has("</think>")) {
            f.thinking = SWITCH; f.think_off = "<think>\n\n</think>\n\n"; if (ends("<think>\\n")) f.think_on = "<think>\n";
            else if (ends("<think>")) { f.think_on = f.thought_a = "<think>"; f.think_off = f.thought_b = "</think>"; }
        }
        if (has("<｜tool▁call▁begin｜>")) {
            const bool fenced = has("```json"); f.list_at = AFTER; f.goes_on = true; f.call_mark = f.call_a = "<｜tool▁calls▁begin｜>"; f.name_a = std::string("<｜tool▁call▁begin｜>") + (fenced ? "function<｜tool▁sep｜>" : ""); f.name_b = fenced ? "\n```json\n" : "<｜tool▁sep｜>"; f.call_b = std::string(fenced ? "\n```" : "") + "<｜tool▁call▁end｜><｜tool▁calls▁end｜>";
            f.result_a = std::string(fenced ? "<｜tool▁outputs▁begin｜>" : "") + "<｜tool▁output▁begin｜>"; f.result_b = std::string("<｜tool▁output▁end｜>") + (fenced ? "<｜tool▁outputs▁end｜>" : "");
            f.list_a = "## Tools\nYou have access to the following tools:\n"; f.item = "\n### %n\nDescription: %d\n\nParameters: %p\n"; f.list_b = "\nIMPORTANT: ALWAYS adhere to this exact format for tool use:\n" + f.call_a + f.name_a + "tool_call_name" + f.name_b + (fenced ? "{\"some_arg\": \"some_value\"}" : "tool_call_arguments") + f.call_b + "\n\nWhere:\n\n- `tool_call_name` must be an exact match to one of the available tools\n- `tool_call_arguments` must be valid JSON that strictly follows the tool's Parameters Schema";
        }
    } else if (has("<|start_of_role|>")) {
        around("<|start_of_role|>", "<|end_of_role|>", "<|end_of_text|>\n"); system_literal(); if (has("system_message + \" You are a helpful AI assistant.\"")) tells(f.system[0] + " You are a helpful AI assistant.");
        if (has("<tool_call>") && has("\\\"arguments\\\": ")) { hermes(); f.list_a = text("You are a helpful assistant with access to the following tools"); f.list_b = "\n" + text("</tools>\n\nFor each"); f.result_a = f.user_a + "\n<tool_response>\n"; }
    } else if (has("<seed:bos>") || (has("bos_token") && has("<seed:think>"))) {
        around("<seed:bos>", "\n", "<seed:eos>"); f.begin.clear();
        if (has("<seed:cot_budget_reflect>")) { f.thinking = SWITCH; f.thought_a = "<seed:think>"; f.thought_b = "</seed:think>"; f.opening[0] = trimmed(text("You are an intelligent assistant that can answer questions in one step")) + "\n"; f.apart = -1; f.think_off = "<seed:think>\n<seed:cot_budget_reflect>The current thinking budget is 0, so I will directly start answering the question.</seed:cot_budget_reflect>\n</seed:think>"; }
    } else if (has("]~b]")) { f.begin = "]~!b["; f.user_a = "]~b]user\n"; f.reply_a = "]~b]ai\n"; f.user_b = f.reply_b = "[e~[\n"; system(FIRST, "]~b]system\n", "[e~[\n"); f.thinking = SWITCH; f.think_on = "<think>\n"; f.think_off = "<think>\n\n</think>\n\n"; tells(text("You are MiniMax")); }
    else if (has("<｜hy_Assistant｜>")) { f.begin = "<｜hy_begin▁of▁sentence｜>"; f.user_a = "<｜hy_User｜>"; f.reply_a = "<｜hy_Assistant｜>"; f.reply_b = "<｜hy_place▁holder▁no▁2｜>"; system(FIRST, "", "<｜hy_place▁holder▁no▁3｜>"); }
    else if (has("<|extra_0|>")) { f.begin = "<|startoftext|>"; f.user_b = "<|extra_0|>"; f.reply_b = "<|eos|><|startoftext|>"; system(FIRST, "", "<|extra_4|>"); }
    else if (has("<|end_of_sentence|>") && has("Assistant: ")) { f.begin = "<|begin_of_sentence|>"; f.user_a = "User: "; f.user_b = "\n"; f.reply_a = "Assistant: "; f.reply_b = "<|end_of_sentence|>"; system(ANYWHERE, "", "\n"); }
    else if (const size_t u = t.find("<|user|>"); u != std::string::npos && has("<|assistant|>")) {
        around("<|", "|>\n", eos + "\n"); if (t.substr(u, t.find("%}", u) - u).find("eos_token") == std::string::npos) f.user_b = f.system_b = "\n";
    }
    else if (has("### Instruction:")) { f.user_a = "### Instruction:\n"; f.user_b = "\n"; f.reply_a = "### Response:\n"; f.reply_b = has("<|EOT|>") ? "\n<|EOT|>\n" : eos + "\n"; if (has("<|EOT|>")) { system(FIRST, "", ""); tells(text("You are an AI programming assistant")); } }
    else if (has("USER: ") && has("ASSISTANT:")) { f.user_a = "USER: "; f.user_b = " "; f.reply_a = "ASSISTANT:"; f.reply_b = eos; f.lead = " "; }
    else { f.user_a = "User: "; f.user_b = "\n\n"; f.reply_a = "Assistant:"; f.reply_b = eos; f.lead = " "; if (has("== 'system' %}{{ message['content']")) system(FIRST, "", "\n\n"); }
    if (starts(f.user_a, f.begin)) f.begin.clear();  // the mark of every message, not of the start
    if (f.call_end.empty()) f.call_end = f.reply_b;
    return f;
}
Pieces ChatFormat::open(int effort, const std::string& told, const std::vector<Function>& known) const {
    Pieces p; const Pieces tools = known.empty() ? p : list(known); const bool think = effort > 0, within = !tools.empty() && (list_at == BEFORE || list_at == AFTER); const std::time_t now = std::time(nullptr); const std::string head = with_dates(opening[think], now), text = told.empty() ? with_dates(system[think], now) : told;
    const std::map<char, std::string> v{{'e', efforts.empty() ? "" : efforts[effort]}, {'c', tools.empty() ? "" : call_hint}, {'n', known.empty() ? "" : known[0].name}}; fill(p, with_dates(begin, now), v); if (has_system == NONE) return p;
    auto message = [&](const std::string& a, const std::string& s, bool list) {
        if (a.empty() && s.empty() && !list) return;
        p.push_back({true, system_a}); fill(p, a, v); if (!a.empty() && a.back() != '\n' && !s.empty()) p.push_back({true, "\n\n"});
        if (list && list_at == BEFORE) { append(p, tools); if (!s.empty()) p.push_back({true, "\n\n"}); }
        if (!s.empty()) append(p, {{true, told_a}, {false, s}}), fill(p, told_b, v);
        if (list && list_at == AFTER) { if (told_b.empty() && around_text.empty() && !(a + s).empty()) p.push_back({true, "\n\n"}); append(p, tools); }
        fill(p, closing[!tools.empty()], v); p.push_back({true, system_b});
    };
    if (apart > 0) message(head, "", within);
    if (!tools.empty() && list_at == ABOVE) append(p, tools);
    message(apart ? "" : head, text, within && apart <= 0); if (apart < 0) message(head, "", false);
    if (!tools.empty() && list_at == BELOW) append(p, tools);
    return p;
}
Pieces ChatFormat::question(const std::string& s, bool think, bool first, const std::string& told, const std::vector<Function>& known) const {
    Pieces p, front; const Pieces tools = known.empty() ? p : this->list(known); const bool within = list_at == BEFORE || list_at == AFTER, tell = !told.empty() && (!first || has_system == NONE), list = !tools.empty() && (!first || list_at >= AT_QUESTION);
    if (list && !within && list_at != IN_QUESTION) append(p, tools);
    if (tell) front.push_back({false, told});
    if (list && within) { if (tell) front.insert(apart > 0 || list_at == BEFORE ? front.begin() : front.end(), {true, "\n\n"}); front.insert(apart > 0 || list_at == BEFORE ? front.begin() : front.end(), tools.begin(), tools.end()); }
    if (cut && !apart && !front.empty()) front = {{false, flat(front)}};
    if (!front.empty()) { if (has_system == ANYWHERE && !first) { p.push_back({true, system_a}); append(p, front); p.push_back({true, system_b}); front.clear(); } else front.push_back({true, "\n\n"}); }
    p.push_back({true, user_a}); if (list && list_at == IN_QUESTION) append(p, tools);
    append(p, front); p.push_back({false, trim ? trimmed(s) : s}); if (!think) p.push_back({true, user_off});
    p.push_back({true, user_b}); return p;
}
Pieces ChatFormat::answer(bool think, bool after_result) const { if (goes_on && after_result) return {}; return {{true, reply_a}, {true, think ? think_on : think_off}}; }
Pieces ChatFormat::answered(const std::string& thought, const std::string& s, bool calls, bool after_result) const {
    Pieces p; const bool on = goes_on && after_result, headed = !heading.empty(); if (!on) p.push_back({true, reply_a});
    // The line break that the model wrote before the end of its thought is part of the layout.
    if (!thought.empty()) { append(p, {{true, thought_a}, {false, thought.ends_with('\n') && thought_b[0] == '\n' ? thought.substr(0, thought.size() - 1) : thought}, {true, thought_b}}); if (headed) p.push_back({true, reply_a}); }
    if (calls && call_alone && s.empty()) return p;
    if (headed || (thought.empty() && !on && thinking != ALWAYS)) p.push_back({true, think_off});
    if (!calls || !s.empty()) append(p, {{true, lead}, {false, s}});
    if (calls && call_alone) p.push_back({true, reply_b + reply_a});
    return p;
}
std::string ChatFormat::end(bool in_thought, bool calls) const { return (in_thought && heading.empty() ? thought_b : "") + (calls ? call_end : reply_b); }

Pieces ChatFormat::list(const std::vector<Function>& functions) const {
    if (!around_text.empty()) {
        Pieces p; const std::string q = around_text; const auto text = [&](const std::string& s) { append(p, {{true, q}, {false, s}, {true, q}}); };
        for (auto& f : functions) {
            append(p, {{true, "<|tool>declaration:"}, {false, f.name}, {true, "{description:"}}); text(f.what); p.push_back({true, ",parameters:{properties:{"}); const char* comma = "";
            for (auto& [k, what] : std::map<std::string, std::string>(f.args.begin(), f.args.end())) { append(p, {{true, comma}, {false, k}, {true, ":{description:"}}); text(what); p.push_back({true, ",type:" + q + "STRING" + q + "}"}); comma = ","; }
            p.push_back({true, "},required:["}); comma = ""; for (auto& [k, what] : f.args) { p.push_back({true, comma}); text(k); comma = ","; }
            p.push_back({true, "],type:" + q + "OBJECT" + q + "}}<tool|>"});
        }
        return p;
    }
    Pieces p{{true, list_a}};
    for (auto& f : functions) {
        Json props = Json::object(), names = Json::array(); for (auto& [k, what] : f.args) { props.set(k, Json::object({{"type", "string"}, {"description", what}})); names.a.push_back(k); }
        Json args = Json::object({{"type", "object"}, {"properties", props}, {"required", names}}); if (closed) args.set("additionalProperties", false);
        const Json bare = Json::object({{"name", f.name}, {"description", f.what}, {"parameters", args}}), whole = Json::object({{"type", "function"}, {"function", bare}});
        const std::map<char, std::string> v{{'n', f.name}, {'d', f.what}, {'p', written(args, *this)}, {'f', written(bare, *this)}, {'j', written(whole, *this)}, {'r', written(names, *this)}};
        if (&f != &functions[0]) p.push_back({true, between});
        fill(p, item, v); for (auto& [k, what] : f.args) fill(p, arg, {{'n', k}, {'d', what}});
        fill(p, item_b, v);
    }
    p.push_back({true, list_b}); if (cut && !apart) return {{false, flat(p)}};  // as it was when that was measured
    return p;
}
Pieces ChatFormat::call(const std::string& name, int number, const std::string& key, const std::string& value) const {
    Pieces p{{true, call_a}, {true, name_a}}; if (name.empty()) return p;
    p.push_back({false, name}); fill(p, name_b, {{'i', number_of(number, digits)}, {'n', name}});
    if (!around_text.empty()) append(p, {{false, key}, {true, ":" + around_text}, {false, value}});
    else if (key_a.empty()) { std::string s = Json(value).dump(); s.pop_back(); p.push_back({true, "{\"" + key + "\": "}); p.push_back({false, s}); }
    else append(p, {{true, key_a}, {false, key}, {true, key_b}, {false, value}});
    return p;
}
Pieces ChatFormat::call(const std::string& name, int number, const std::vector<std::pair<std::string, std::string>>& args) const {
    Pieces p = call(name, number, args[0].first, args[0].second);
    for (size_t i = 1; i < args.size(); i++) if (!around_text.empty()) append(p, {{true, around_text + ","}, {false, args[i].first}, {true, ":" + around_text}, {false, args[i].second}}); else if (key_a.empty()) { std::string s = Json(args[i].second).dump(); s.pop_back(); append(p, {{true, "\", \"" + args[i].first + "\": "}, {false, s}}); } else append(p, {{true, value_b + key_a}, {false, args[i].first}, {true, key_b}, {false, args[i].second}});
    p.push_back({true, !around_text.empty() ? around_text + "}" : key_a.empty() ? "\"}" : value_b.substr(0, value_b.find_last_not_of(" \n") + 1)}); return p;
}
Pieces ChatFormat::result(const std::string& text, const Call& c, int number) const {
    if (list_at == NOWHERE) return question(text, true, false);
    Pieces p; const std::map<char, std::string> v{{'n', c.name}, {'i', c.id.empty() ? number_of(number, digits) : c.id}};
    fill(p, result_a, v); p.push_back({false, quoted ? Json(text).dump() : text}); fill(p, result_b, v); return p;
}

// Models vary the spaces and leave out what they think superfluous, so only names, values and the marks around them are looked at.
std::vector<ChatFormat::Call> ChatFormat::calls(const std::string& s) const {
    std::vector<Call> r; if (list_at == NOWHERE) return r;
    const bool json = starts(name_a, "{"); const size_t again = name_b.find("%n"), line = name_b.rfind('\n', again) + 1;  // some layouts name it twice
    const std::string before = json ? "\"name\"" : again != std::string::npos ? name_b.substr(line, again - line) : trimmed(name_a), key = trimmed(key_a), key_end = trimmed(key_b), value_end = trimmed(value_b), close = call_b.substr(0, call_b.find('>') + 1);
    auto word = [&](size_t p) { return p < s.size() && (std::isalnum((unsigned char)s[p]) || s[p] == '_' || s[p] == '-'); }; auto read = [&](size_t& p) { std::string w; while (word(p)) w += s[p++]; return w; };
    for (size_t p = 0, next; (p = s.find(before, p)) != std::string::npos; p = next) {
        Call c; next = p += before.size(); while (p < s.size() && (s[p] == ' ' || (json && (s[p] == ':' || s[p] == '"')))) p++;
        c.name = read(p); while (p + 1 < s.size() && s[p] == ':' && std::isalpha((unsigned char)s[p + 1])) c.name = read(++p);  // call:look
        const size_t end = std::min({s.find(before, p), key.empty() ? s.size() : s.find(close, p), s.size()});
        std::string* last = nullptr; const auto stray = [&](size_t from, size_t to) { if (last && last->empty() && from < to) *last = trimmed(s.substr(from, to - from)); };  // what stands behind an argument that was closed while it was empty
        if (const size_t i = name_b.find("%i"); i != std::string::npos && starts(s, name_b.substr(0, i), p)) { p += i; c.id = read(p); }
        if (const std::string& q = around_text; !q.empty()) {  // {name:<text>,name:<text>}
            size_t a = p; while (a < s.size() && s[a] == ' ') a++;
            if (a < s.size() && s[a] == '{') for (a++;;) {
                while (a < s.size() && (s[a] == ' ' || s[a] == ',' || s[a] == '\n')) a++;
                if (a >= s.size()) break;
                if (s[a] == '}') { c.end = next = a + 1; break; }
                const size_t colon = s.find(':', a); if (colon == s.npos) break;
                std::string k = trimmed(s.substr(a, colon - a)); for (size_t i; (i = k.find(q)) != k.npos;) k.erase(i, q.size());
                a = colon + 1; std::string& x = c.args[k]; const bool several = a < s.size() && s[a] == '['; if (several) a++;
                for (bool more = true; more;) {  // a text, a list of them, or a number
                    while (several && a < s.size() && (s[a] == ' ' || s[a] == ',')) a++;
                    if (several && a < s.size() && s[a] == ']') { a++; break; }
                    const bool marked = starts(s, q, a); if (marked) a += q.size();
                    const size_t e = marked ? s.find(q, a) : s.find_first_of(several ? ",]" : ",}", a), to = std::min(e, s.size()); x += (x.empty() ? "" : "\n") + s.substr(a, to - a);
                    a = e == s.npos ? s.size() : e + (marked ? q.size() : 0); more = several && a < s.size();
                }
            }
            next = std::max(next, std::min(a, s.size()));
        } else if (!key.empty()) { for (size_t a, b, e; (a = s.find(key, p)) < end; p = next = e + (e < end ? value_end.size() : 0)) {
            stray(p, a);
            a += key.size(); b = s.find(key_end, a); if (b >= end) break;
            e = std::min(s.find(value_end, b), end); (last = &c.args[trimmed(s.substr(a, b - a))])->assign(trimmed(s.substr(b + key_end.size(), e - b - key_end.size()))); c.end = e < end ? e + value_end.size() : 0;
        } stray(p, end); } else if (size_t a = json ? std::min(s.find("\"arguments\"", p), s.find("\"parameters\"", p)) : p; a < end && (a = s.find('{', a)) < end) {
            size_t e = a; int depth = 0; for (bool in = false; e < s.size(); e++) { if (in) { if (s[e] == '\\') e++; else in = s[e] != '"'; } else if (s[e] == '"') in = true; else if (s[e] == '{') depth++; else if (s[e] == '}' && !--depth) break; }
            if (e < s.size()) try {
                for (auto& [k, v] : Json::parse(s.substr(a, e + 1 - a)).o) { std::string& x = c.args[k]; if (v.type == Json::Array) for (const Json& y : v.a) x += (x.empty() ? "" : "\n") + (y.type == Json::String ? y.s : y.dump()); else x = v.type == Json::String ? v.s : v.dump(); }
                c.end = next = e + 1; if (const size_t i = s.find("\"id\"", next); json && i < s.find(before, next)) { size_t q = i + 4; while (q < s.size() && !word(q)) q++; c.id = read(q); }
            } catch (const std::exception&) {}
        }
        r.push_back(std::move(c));
    }
    return r;
}
bool ChatFormat::complete(const std::string& said, const std::vector<Function>& known, int number, std::string& rest) const {
    const auto all = calls(said); if (all.empty() || !all.back().end) return false;
    const Call& c = all.back(); Pieces p; fill(p, call_b, {{'i', c.id.empty() ? number_of(number, digits) : c.id}}); std::string to_come = flat(p);
    if (!key_a.empty()) {
        const auto f = std::find_if(known.begin(), known.end(), [&](auto& x) { return x.name == c.name; }); if (f == known.end() || !std::all_of(f->args.begin(), f->args.end(), [&](auto& a) { return c.args.count(a.first); })) return false;
        to_come = value_b.substr(value_b.find_last_not_of(" \n") + 1) + to_come;
    }
    const std::string tail = said.substr(c.end); if (!starts(to_come, tail)) return false;
    rest = to_come.substr(tail.size()); return true;
}

bool ChatFormat::ended(const std::string& said, const std::string& with, const std::vector<Function>& known, int number, std::string& rest) const {
    const std::string end = with + (!around_text.empty() ? around_text + "}" : key_a.empty() ? "\"}" : value_b.substr(0, value_b.find_last_not_of(" \n") + 1)); std::string more; if (!complete(said + end, known, number, more)) return false;
    rest = end + more; return true;
}

ChatFormat ChatFormat::of(const PackDir& d, const Tokenizer& t) {
    const auto name = [&](const char* k) { const int64_t i = d.i(k, -1); return i < 0 ? std::string() : t.name((int)i); };
    ChatFormat f = detect(d.text("architecture"), d.text("chat_template"), name("bos_token_id"), name("eos_token_id"), t.starts_with_bos());
    if (t.special(mark_in(f.thought_b)) < 0) f.thinking = NEVER;
    // The tokenizer of the Phi models swallows white space next to marks.
    if (starts(d.text("architecture"), "phi")) { f.trim = true; for (std::string* s : {&f.system_a, &f.system_b, &f.user_a, &f.user_b, &f.reply_a, &f.reply_b}) if (!s->empty() && s->back() == '\n') s->pop_back(); }
    // A template can come from a relative whose vocabulary knows more.
    for (const std::string* s : {&f.call_a, &f.name_a, &f.name_b, &f.call_b, &f.result_a, &f.result_b}) for (size_t p = 0; p < s->size(); p++) {
        const std::string m = mark_in(s->substr(p)); if (m.empty()) break;
        p = s->find(m, p) + m.size() - 1; if ((starts(m, "<|") || starts(m, "<｜") || m[0] == '[') && m.find_first_of("\"{%") == std::string::npos && t.special(m) < 0) f.list_at = NOWHERE;
    }
    if (!f.call_mark.empty() && t.special(f.call_mark) < 0) f.list_at = NOWHERE;
    if (f.list_at == NOWHERE) f.call_end = f.reply_b;
    for (const std::string* s : {&f.begin, &f.user_a, &f.reply_b}) if (!s->empty() && f.heading.empty()) { ChatWriter w(t); w.layout(*s); for (int id : w.tokens) if (t.is_control(id) && s != &f.begin) f.stops.push_back(t.name(id)); }
    return f;
}

// Without its white space, which every model sets as it likes.
static std::string packed(const std::string& s) { std::string r; for (char c : s) if (c != ' ' && c != '\n') r += c; return r; }
ReplyReader::ReplyReader(const ChatFormat& f, Part first, const std::vector<Function>& calls, bool begun) : f_(f), part_(first), calls_(!calls.empty() && f.list_at != ChatFormat::NOWHERE), said_(begun && first == TEXT), heading_(false), open_(mark_in(f.thought_a)), close_(mark_in(f.thought_b)) {
    if (!open_.empty()) after_ = f.thought_a.substr(f.thought_a.find(open_) + open_.size());
    if (first == THOUGHT && !begun && f.think_on.empty()) { part_ = TEXT; heading_ = !f.heading.empty(); }  // the model begins the thought itself
    if (calls_ && f.call_mark.empty() && f.heading.empty()) for (auto& c : calls) starts_.push_back(packed(f.call_a + f.name_a + c.name));
}
std::vector<ReplyReader::Bit> ReplyReader::push(const std::string& text, const std::string& mark) {
    std::vector<Bit> r; const Bit now{CALL, !mark.empty(), mark.empty() ? text : mark};
    if (heading_) {
        head_.push_back(now); if (mark != f_.heading) return r;
        std::string h; for (auto& b : head_) h += b.s;
        const size_t to = h.find("to="); const std::string who = to == std::string::npos ? "" : h.substr(to + 3, h.find_first_of(" <", to) - to - 3);
        heading_ = false; part_ = h.find("analysis") != std::string::npos || who == "self" ? THOUGHT : calls_ && !who.empty() && who != "user" && who != "commentary" ? CALL : TEXT; last_ = h.find("commentary") == std::string::npos;
        if (part_ == CALL) { size_t n = 0; for (auto& b : head_) { if (!starts(h, f_.reply_a) || n >= f_.reply_a.size()) r.push_back(b); n += b.s.size(); } }
        head_.clear(); return r;
    }
    if (!f_.heading.empty() && (mark == f_.reply_b || mark == close_)) { over_ = part_ == CALL || (mark == f_.reply_b && (mark != close_ || (part_ == TEXT && last_))); heading_ = !over_; return r; }
    if (part_ == CALL) return {now};
    if (!mark.empty() && part_ == THOUGHT && mark == close_) { part_ = TEXT; return r; }
    if (!mark.empty() && part_ == TEXT && mark == open_ && !said_) { part_ = THOUGHT; skip_ = after_; return r; }
    if (!mark.empty() && part_ == TEXT && mark == close_ && at_line_) return r;  // the end of a thought that never began
    if (!text.empty() && starts(skip_, text)) { skip_.erase(0, text.size()); return r; }
    skip_.clear();
    if (!mark.empty() && part_ == TEXT && calls_ && mark == f_.call_mark) { part_ = CALL; return {now}; }
    if (part_ == TEXT && !said_ && !starts_.empty()) {
        held_ += text; const std::string p = packed(held_); bool open = false;
        for (auto& s : starts_) { if (starts(p, s)) { part_ = CALL; return {{CALL, false, held()}}; } open = open || starts(s, p); }
        if (open) return r;
        said_ = true; return {{TEXT, false, held()}};
    }
    said_ = said_ || (part_ == TEXT && !packed(text).empty()); if (!text.empty()) at_line_ = text.back() == '\n', r.push_back({part_, !mark.empty(), text});
    return r;
}

void ChatWriter::layout(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        size_t len = 0; const int id = t_.special_at(s.substr(i), len);
        if (id < 0) { plain_ += s[i++]; continue; }
        flush(); tokens.push_back(id); i += len;
    }
}
const std::string& ChatWriter::secret() { static const std::string s = [] { std::random_device d; std::string r; for (int i = 0; i < 4; i++) r += std::to_string(d()) + "-"; return r; }(); return s; }
void ChatWriter::text(std::string_view s) {
    for (size_t a; (a = s.find(kPlace + secret())) != std::string_view::npos;) {
        const size_t begin = a + 1 + secret().size(), b = s.find(kPlace, begin), e = b == std::string_view::npos ? b : s.find(kPlace, b + 1); if (e == std::string_view::npos) break;
        plain_ += s.substr(0, a); pictures.push_back({std::string(s.substr(begin, b - begin)), std::atoi(std::string(s.substr(b + 1, e - b - 1)).c_str())}); s.remove_prefix(e + 1);
        layout("<|vision_start|>"); tokens.insert(tokens.end(), size_t(pictures.back().tokens), t_.special("<|image_pad|>")); layout("<|vision_end|>");
    }
    plain_ += s;
}
void ChatWriter::flush() {
    if (t_.space_first() && plain_.size() > 1 && plain_[0] == ' ') plain_.erase(0, 1);  // the tokenizer puts it there itself
    if (plain_.empty()) return;
    const auto v = t_.encode(plain_); tokens.insert(tokens.end(), v.begin(), v.end()); plain_.clear();
}

}  // namespace mk
