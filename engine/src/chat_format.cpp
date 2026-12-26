#include "chat_format.h"

#include <algorithm>
#include <ctime>
#include <stdexcept>

#include "pack.h"
#include "tokenizer.h"

namespace mk {
namespace {
std::string today(const char* how, int shift = 0) { const std::time_t t = std::time(nullptr) + shift; std::tm l{}; 
#ifdef _WIN32
    localtime_s(&l, &t);
#else
    localtime_r(&t, &l);
#endif
    char b[64]; const size_t n = std::strftime(b, sizeof b, how, &l); return {b, n}; }

// The string expression starting at `p`: quoted pieces joined by +, where the current date may be one of them.
bool literal(const std::string& s, size_t p, std::string& out) {
    out.clear(); auto skip = [&] { while (p < s.size() && std::string_view(" \t\r\n").find(s[p]) != std::string_view::npos) p++; };
    for (;;) {
        skip(); if (p >= s.size()) return false;
        if (s.compare(p, 12, "strftime_now") == 0) { const size_t a = s.find_first_of("'\"", p), b = a == std::string::npos ? a : s.find(s[a], a + 1); if (b == std::string::npos) return false; out += today(s.substr(a + 1, b - a - 1).c_str()); p = s.find(')', b); if (p == std::string::npos) return false; p++; }
        else if (s[p] == '"' || s[p] == '\'') {
            const char q = s[p++]; for (; p < s.size() && s[p] != q; p++) { if (s[p] != '\\' || p + 1 >= s.size()) { out += s[p]; continue; } const char c = s[++p]; out += c == 'n' ? '\n' : c == 't' ? '\t' : c; }
            if (p++ >= s.size()) return false;
        } else if (s.compare(p, 5, "today") == 0) { out += today("%Y-%m-%d"); p += s.compare(p, 10, "today_date") ? 5 : 10; }
        else if (s.compare(p, 9, "yesterday") == 0) { out += today("%Y-%m-%d", -86400); p += s.compare(p, 14, "yesterday_date") ? 9 : 14; }
        else return false;
        skip(); if (p < s.size() && s[p] == '+') p++; else return p < s.size() && (s[p] == '-' || s[p] == '%');
    }
}
}  // namespace

ChatFormat ChatFormat::detect(const std::string& arch, const std::string& t, const std::string& bos, const std::string& eos, bool add_bos) {
    ChatFormat f; auto has = [&](std::string_view s) { return t.find(s) != std::string::npos; };
    if (add_bos || has("bos_token") || (!bos.empty() && has(bos + "'"))) f.begin = bos;
    auto around = [&](const std::string& a, const std::string& mid, const std::string& b, const std::string& user = "user", const std::string& bot = "assistant") {
        f.system_a = a + "system" + mid; f.user_a = a + user + mid; f.reply_a = a + bot + mid; f.system_b = f.user_b = f.reply_b = b;
    };
    // Ends of lines are either written as \n or typed.
    auto line_after = [&](const std::string& s) { return has(s + "\\n") || has(s + "\n") || has(s + "\r\n"); };
    const size_t g = t.rfind("add_generation_prompt"); const std::string tail = g == std::string::npos ? "" : t.substr(g); auto ends = [&](std::string_view s) { return tail.find(s) != std::string::npos; };
    auto system_literal = [&] {
        for (const char* k : {"set default_system_message", "set g4_default_system_message", "set system_message"}) for (size_t p = 0; (p = t.find(k, p)) != std::string::npos; p++) {
            size_t e = p + std::string_view(k).size(); while (e < t.size() && t[e] == ' ') e++;
            if (std::string s; e < t.size() && t[e] == '=' && literal(t, e + 1, s) && !s.empty()) { f.system = s; return; }
        }
    };
    f.trim = has("content | trim") || has("content|trim") || has("['content']|trim") || has("['content'] | trim") || has("content.strip()") || has("content'].strip()");

    // The text in quotes that follows `before` in the template.
    auto quoted = [&](const char* before) -> std::string { size_t p = t.find(before); if (p == std::string::npos) return ""; p = t.find_first_of("'\"", p + std::string_view(before).size()); const size_t e = p == std::string::npos ? p : t.find(t[p], p + 1); return e == std::string::npos ? "" : t.substr(p + 1, e - p - 1); };

    if (arch == "qwen4exp") {
        around("<|im_start|>", "\n", "<|im_end|>\n"); f.thinking = LEVELS; f.think_on = "<think>"; f.think_off = "<think></think>"; f.trim = false;
        for (const char* e : {"off", "low", "high", "xhigh"}) f.efforts.push_back(std::string("Reasoning effort is set to ") + e + ".");
        f.tool_a = "<|im_start|>tool\n"; f.tool_b = "\n<|im_end|>\n";
    } else if (has("<|start|>assistant<|channel|>final<|message|>")) {
        auto first = [&](const char* effort) { return "<|start|>system<|message|>" + quoted("set model_identity =") + "\nKnowledge cutoff: 2024-06\nCurrent date: " + today("%Y-%m-%d") + "\n\nReasoning: " + effort + "\n\n# Valid channels: analysis, commentary, final. Channel must be included for every message.<|end|>"; };
        f.begin = first("low"); f.begin_think = first("medium"); f.system_a = "<|start|>developer<|message|># Instructions\n\n"; f.system_b = "\n\n<|end|>"; f.user_a = "<|start|>user<|message|>"; f.user_b = f.reply_b = f.think_end = "<|end|>"; f.reply_a = "<|start|>assistant"; f.stops = {"<|return|>", "<|call|>"};
        f.thinking = SWITCH; f.think_on = "<|channel|>analysis<|message|>"; f.think_off = "<|channel|>final<|message|>"; f.after_think = f.reply_a + f.think_off; f.head_end = "<|message|>"; f.thought_head = "analysis";
    } else if (has("<|start|>assistant to=self<|message|>")) {
        auto first = [&](const std::string& strength) { return bos + "<|start|>system<|message|>" + quoted("set sys = namespace(parts=[") + "\n\nKnowledge cutoff: " + quoted("cutoff_date | default(") + ".\n\nCurrent date: " + today("%Y-%m-%d") + ".\n\nReasoning strength: " + strength + ".\n\n"
            "Use the appropriate recipient for each message:\n\n- \"self\": private reasoning and tool planning.\n- \"commentary\": user-visible intermediate updates while the assistant will continue working, including messages sent to the user before or between tool calls.\n"
            "- \"user\": messages that end the assistant turn, such as a completed response or clarification question that waits for the user's reply; do not use for pre-tool updates or partial responses.\n\n# Valid recipients: \"self\", \"commentary\", \"user\".<|eot|>"; };
        f.begin = first("8"); f.begin_think = first("512"); f.system_a = "<|start|>system<|message|>"; f.user_a = "<|start|>user<|message|>"; f.system_b = f.user_b = f.reply_b = "<|eot|>"; f.reply_a = "<|start|>assistant";
        f.thinking = SWITCH; f.think_on = " to=self<|message|>"; f.think_off = " to=user<|message|>"; f.think_end = "<|eom|>"; f.after_think = f.reply_a + f.think_off; f.head_end = "<|message|>"; f.thought_head = "to=self";
    } else if (has("<|turn>") && has("<|channel>thought")) {
        around("<|turn>", "\n", "<turn|>\n", "user", "model"); f.trim = true; f.begin_think = f.begin + "<|turn>system\n<|think|>\n<turn|>\n";
        f.thinking = SWITCH; f.think_on = "<|channel>thought\n"; f.think_end = "<channel|>"; f.after_think.clear(); if (ends("<|channel>thought\\n<channel|>")) f.think_off = f.think_on + f.think_end;
    } else if (has("<|im_start|>")) {
        if (has("<|im_sep|>")) around("<|im_start|>", "<|im_sep|>", "<|im_end|>"); else around("<|im_start|>", "\n", "<|im_end|>\n");
        if (const std::string a = "<|im_start|>system\\n"; size_t p = t.find("'" + a) != std::string::npos ? t.find("'" + a) : t.find("\"" + a)) if (p != std::string::npos)
            for (; p != std::string::npos; p = t.find(a, p + 2)) { const size_t s = t.find(a, p) + a.size(), e = t.find_first_of("'\"{<", s); if (e != std::string::npos && e > s && t.compare(e, 10, "<|im_end|>") == 0) { f.system = t.substr(s, e - s); break; } }
        if (const size_t p = t.find("\"You are a helpful AI assistant named SmolLM"), q = p == std::string::npos ? p : t.find("\"You are a helpful AI assistant named SmolLM", p + 1); q != std::string::npos) {
            const std::string head = "## Metadata\n\nKnowledge Cutoff Date: June 2025\nReasoning Mode: ", mid = "\n\n## Custom Instructions\n\n"; std::string a, b;
            if (literal(t, p, a) && literal(t, q, b)) { f.system_think = head + "/think" + mid + a; f.system = head + "/no_think" + mid + b; }
        }
        if (has("</think>")) {
            f.thinking = SWITCH; f.think_off = "<think>\n\n</think>\n\n"; if (!ends("</think>\\n\\n") && ends("</think>\\n")) f.think_off.pop_back();
            std::string rest = tail; for (size_t p; (p = rest.find("<think>\\n\\n</think>")) != std::string::npos;) rest.erase(p, 19);
            if (rest.find("<think>\\n") != std::string::npos) f.think_on = "<think>\n";
        }
    } else if (has("<|start_header_id|>")) {
        around("<|start_header_id|>", "<|end_header_id|>\n\n", "<|eot_id|>");
        if (has("Cutting Knowledge Date: December 2023")) f.system = "Cutting Knowledge Date: December 2023\nToday Date: " + (has("strftime_now") ? today("%d %b %Y") : "26 Jul 2024") + "\n\n";
        f.stops = {"<|eom_id|>", "<|end_of_text|>"};
    } else if (has("<start_of_turn>")) { around("<start_of_turn>", "\n", "<end_of_turn>\n", "user", "model"); f.system_in_user = true; }
    else if (has("[INST]")) {
        const bool spaced = has("' [INST] '") || has("\" [INST] \"") || has(" [INST] "), after = spaced || has("[INST] "), first = has("bos_token + '[INST]") || has("bos_token + \"[INST]");
        f.user_a = std::string(first ? bos : "") + (spaced ? " " : "") + "[INST]" + (after ? " " : ""); f.user_b = spaced || first ? " [/INST]" : "[/INST]"; f.reply_b = (first ? " " : "") + eos; f.system_in_user = true; if (first) f.begin.clear();
        if (after || first) f.lead = " ";
        if (has("[SYSTEM_PROMPT]")) { f.system_in_user = false; f.system_a = has("[SYSTEM_PROMPT] ") ? "[SYSTEM_PROMPT] " : "[SYSTEM_PROMPT]"; f.system_b = "[/SYSTEM_PROMPT]"; system_literal(); }
    } else if (has("[gMASK]")) {
        const std::string n = line_after("<|user|>") ? "\n" : ""; f.begin = "[gMASK]<sop>";
        f.system_a = "<|system|>" + n; f.user_a = "<|user|>" + n; f.reply_a = "<|assistant|>"; f.stops = {"<|observation|>", "<|endoftext|>"};
        if (has("Reasoning Effort: ")) {
            f.thinking = LEVELS; f.think_on = "<think>"; f.think_off = "<think></think>"; f.trim = false;
            f.effort_alone = true; for (const char* e : {"Low", "Low", "High", "Max"}) f.efforts.push_back(std::string("Reasoning Effort: ") + e);
        } else if (has("</think>")) { f.thinking = SWITCH; if (n.empty()) { f.think_on = "<think>"; f.think_off = "</think>"; } else { f.think_off = "\n<think></think>"; f.user_off = has("/nothink") ? "/nothink" : ""; f.lead = "\n"; } }
        else if (ends("<|assistant|>\\n") || ends("<|assistant|>\n")) f.reply_a += "\n"; else f.lead = "\n";
    } else if (has("<|end|>") && has("<|assistant|>")) {
        const std::string n = line_after("<|user|>") ? "\n" : ""; f.system_a = "<|system|>" + n; f.user_a = "<|user|>" + n; f.reply_a = "<|assistant|>" + n; f.system_b = f.user_b = f.reply_b = "<|end|>" + n; f.stops = {"<|endoftext|>"};
    } else if (has("<｜Assistant｜>")) {
        f.begin = "<｜begin▁of▁sentence｜>"; f.user_a = "<｜User｜>"; f.reply_a = "<｜Assistant｜>"; f.reply_b = "<｜end▁of▁sentence｜>"; f.system_in_user = true;
        if (has("</think>")) { f.thinking = SWITCH; const bool line = ends("<think>\\n"); f.think_on = line ? "<think>\n" : "<think>"; f.think_off = line ? "<think>\n\n</think>\n\n" : has("<think></think>") ? "<think></think>" : "</think>"; }
    } else if (has("<|start_of_role|>")) {
        around("<|start_of_role|>", "<|end_of_role|>", "<|end_of_text|>\n"); system_literal(); if (has("system_message + \" You are a helpful AI assistant.\"")) f.system += " You are a helpful AI assistant.";
    } else if (has("<seed:bos>") || (has("bos_token") && has("<seed:think>"))) { around("<seed:bos>", "\n", "<seed:eos>"); f.begin.clear(); }
    else if (has("<｜hy_Assistant｜>")) { f.begin = "<｜hy_begin▁of▁sentence｜>"; f.user_a = "<｜hy_User｜>"; f.reply_a = "<｜hy_Assistant｜>"; f.reply_b = "<｜hy_place▁holder▁no▁2｜>"; f.system_in_user = true; }
    else if (has("<|end_of_sentence|>") && has("Assistant: ")) { f.user_a = "User: "; f.user_b = "\n"; f.reply_a = "Assistant: "; f.reply_b = "<|end_of_sentence|>"; f.system_in_user = true; }
    else if (has("<|assistant|>") && has("<|user|>")) { f.system_a = "<|system|>\n"; f.user_a = "<|user|>\n"; f.reply_a = "<|assistant|>\n"; f.system_b = f.user_b = f.reply_b = eos + "\n"; }
    else if (has("### Instruction:")) { f.user_a = "### Instruction:\n"; f.user_b = "\n"; f.reply_a = "### Response:\n"; f.reply_b = has("<|EOT|>") ? "\n<|EOT|>\n" : eos + "\n"; f.system_in_user = true; }
    else if (has("USER: ") && has("ASSISTANT:")) { f.user_a = "USER: "; f.user_b = " "; f.reply_a = "ASSISTANT:"; f.reply_b = eos; f.lead = " "; f.system_in_user = true; }
    else { f.user_a = "User: "; f.user_b = "\n\n"; f.reply_a = "Assistant:"; f.reply_b = eos; f.lead = " "; f.system_in_user = true; }
    if (f.system_a.empty()) f.system_in_user = true;
    if (f.thinking == LEVELS) f.after_think.clear();
    return f;
}
std::string ChatFormat::system_text(bool think) const {
    return think && !system_think.empty() ? system_think : system;
}
static std::string trimmed(const std::string& s) { const char* w = " \t\r\n"; const size_t a = s.find_first_not_of(w); return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(w) + 1 - a); }
ChatFormat::Pieces ChatFormat::open(bool think) const {
    Pieces p{{true, think && !begin_think.empty() ? begin_think : begin}}; const std::string s = system_text(think);
    if (!system_in_user && !s.empty()) p.insert(p.end(), {{true, system_a}, {false, s}, {true, system_b}});
    return p;
}
ChatFormat::Pieces ChatFormat::note(const std::string& s) const { return {{true, system_a}, {false, s}, {true, system_b}}; }
ChatFormat::Pieces ChatFormat::question(const std::string& s, bool think, bool first) const {
    Pieces p{{true, user_a}}; if (first && system_in_user && !system.empty()) p.push_back({false, system_text(think) + "\n\n"});
    p.push_back({false, trim ? trimmed(s) : s}); if (!think) p.push_back({true, user_off});
    p.push_back({true, user_b}); return p;
}
ChatFormat::Pieces ChatFormat::answer(bool think) const { return {{true, reply_a}, {true, think ? think_on : think_off}}; }
ChatFormat::Pieces ChatFormat::answered(const std::string& thought, const std::string& s) const {
    if (thought.empty()) return {{true, reply_a}, {true, think_off + lead}, {false, s}};
    return {{true, reply_a}, {true, think_on.empty() ? "<think>\n" : think_on}, {false, thought}, {true, think_end + after_think}, {false, s}};
}
// Only the marks at both ends belong to the layout: what stands between them the model may have copied from anywhere.
ChatFormat::Pieces ChatFormat::called(const std::string& s) {
    const std::string a = "<tool_call>", b = "</tool_call>"; const bool begun = s.rfind(a, 0) == 0, ended = begun && s.size() >= a.size() + b.size() && s.compare(s.size() - b.size(), b.size(), b) == 0;
    if (!begun) return {{false, s}};
    return {{true, a}, {false, s.substr(a.size(), s.size() - a.size() - (ended ? b.size() : 0))}, {true, ended ? b : ""}};
}
ChatFormat ChatFormat::of(const PackDir& d, const Tokenizer& t) {
    const auto name = [&](const char* k) { const int64_t i = d.i(k, -1); return i < 0 ? std::string() : t.name((int)i); };
    ChatFormat f = detect(d.text("architecture"), d.text("chat_template"), name("bos_token_id"), name("eos_token_id"), t.starts_with_bos());
    for (const std::string* s : {&f.begin, &f.user_a, &f.reply_b}) if (!s->empty() && (f.head_end.empty() || s == &f.reply_b)) { ChatWriter w(t); w.layout(*s); for (int id : w.tokens) if (t.is_control(id) && s != &f.begin) f.stops.push_back(t.name(id)); }
    return f;
}

void ChatWriter::layout(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        size_t len = 0; const int id = t_.special_at(s.substr(i), len);
        if (id < 0) { plain_ += s[i++]; continue; }
        flush(); tokens.push_back(id); i += len;
    }
}
void ChatWriter::text(std::string_view s) {
    for (size_t a; (a = s.find(kPlace)) != std::string_view::npos;) {
        const size_t b = s.find(kPlace, a + 1), e = b == std::string_view::npos ? b : s.find(kPlace, b + 1); if (e == std::string_view::npos) break;
        plain_ += s.substr(0, a); pictures.push_back({std::string(s.substr(a + 1, b - a - 1)), std::atoi(std::string(s.substr(b + 1, e - b - 1)).c_str())}); s.remove_prefix(e + 1);
        layout("<|vision_start|>"); tokens.insert(tokens.end(), size_t(pictures.back().tokens), t_.special("<|image_pad|>")); layout("<|vision_end|>");
    }
    plain_ += s;
}
void ChatWriter::flush() { if (plain_.empty()) return; const auto v = t_.encode(plain_); tokens.insert(tokens.end(), v.begin(), v.end()); plain_.clear(); }

}  // namespace mk
