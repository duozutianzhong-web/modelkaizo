// Without arguments: checks the recognised layouts of common models. With TEMPLATE_FILE BOS EOS THINK(0|1): prints a
// short conversation laid out for that template, to be compared with what the template itself produces.
#include <cstdio>
#include <fstream>
#include <sstream>

#include "chat_format.h"

using namespace mk;

static std::string talk(const ChatFormat& f, bool think) {
    std::string r; auto add = [&](const ChatFormat::Pieces& p) { for (auto& x : p) r += x.second; };
    add(f.open(think)); if (f.effort_alone) add(f.note(f.efforts[think ? 3 : 0])); add(f.question("Hello", think, true)); add(f.answered("", "Hi there")); r += f.reply_b; add(f.question("How are you?", think, false)); add(f.answer(think)); return r;
}
int main(int argc, char** argv) {
    if (argc > 4) { std::ifstream f(argv[1], std::ios::binary); std::stringstream s; s << f.rdbuf(); std::fputs(talk(ChatFormat::detect("", s.str(), argv[2], argv[3], false), argv[4][0] == '1').c_str(), stdout); return 0; }
    int bad = 0; auto check = [&](const char* what, const std::string& got, const std::string& want) { const bool ok = got == want; std::printf("%-24s %s\n", what, ok ? "ok" : "FAILED"); if (!ok) { std::printf("got:  %s\nwant: %s\n", got.c_str(), want.c_str()); bad++; } };
    auto of = [](const std::string& t, const char* bos = "<s>", const char* eos = "</s>", const char* arch = "") { return ChatFormat::detect(arch, t, bos, eos, false); };
    check("qwen4", talk(of("", "", "", "qwen4exp"), false), "<|im_start|>user\nHello<|im_end|>\n<|im_start|>assistant\n<think></think>Hi there<|im_end|>\n<|im_start|>user\nHow are you?<|im_end|>\n<|im_start|>assistant\n<think></think>");
    check("chatml", talk(of("{{'<|im_start|>' + message['role'] + '\\n' + message['content'] + '<|im_end|>' + '\\n'}}"), false), "<|im_start|>user\nHello<|im_end|>\n<|im_start|>assistant\nHi there<|im_end|>\n<|im_start|>user\nHow are you?<|im_end|>\n<|im_start|>assistant\n");
    check("llama 3", talk(of("{{bos_token}}{{'<|start_header_id|>'}}", "<|begin_of_text|>", "<|eot_id|>"), false), "<|begin_of_text|><|start_header_id|>user<|end_header_id|>\n\nHello<|eot_id|><|start_header_id|>assistant<|end_header_id|>\n\nHi there<|eot_id|><|start_header_id|>user<|end_header_id|>\n\nHow are you?<|eot_id|><|start_header_id|>assistant<|end_header_id|>\n\n");
    check("glm 5.3", talk(of("[gMASK]<sop><|system|>Reasoning Effort: {{ e }}{{ '<think></think>' }}{{ content.strip() }}<|user|>{{ c }}<|assistant|>{{- '<think>' -}}"), true), "[gMASK]<sop><|system|>Reasoning Effort: Max<|user|>Hello<|assistant|><think></think>Hi there<|user|>How are you?<|assistant|><think>");
    check("gemma", talk(of("{{ bos_token }}{{'<start_of_turn>' + role}}", "<bos>", "<eos>"), false), "<bos><start_of_turn>user\nHello<end_of_turn>\n<start_of_turn>model\nHi there<end_of_turn>\n<start_of_turn>user\nHow are you?<end_of_turn>\n<start_of_turn>model\n");
    const std::string gemma4 = "{{ bos_token }}{{- '<|turn>system\\n' -}}{{- '<|channel>thought\\n' -}}{{- '<|turn>model\\n' -}}", closed = "{%- if add_generation_prompt -%}{{- '<|channel>thought\\n<channel|>' -}}{%- endif -%}";
    check("gemma 4 small", talk(of(gemma4, "<bos>", "<eos>"), false), "<bos><|turn>user\nHello<turn|>\n<|turn>model\nHi there<turn|>\n<|turn>user\nHow are you?<turn|>\n<|turn>model\n");
    check("gemma 4 large", talk(of(gemma4 + closed, "<bos>", "<eos>"), true), "<bos><|turn>system\n<|think|>\n<turn|>\n<|turn>user\nHello<turn|>\n<|turn>model\n<|channel>thought\n<channel|>Hi there<turn|>\n<|turn>user\nHow are you?<turn|>\n<|turn>model\n<|channel>thought\n");
    auto rest = [&](const std::string& t, bool think, const char* end) { const std::string r = talk(of(t, ""), think); const size_t p = r.find(end); return p == std::string::npos ? r : r.substr(p + std::string(end).size()); };  // after the first message, which contains the date
    const std::string oss = "{%- set model_identity = \"You are a model.\" %}{{- \"<|start|>assistant<|channel|>final<|message|>\" + message.content }}";
    check("gpt-oss", rest(oss, true, "<|end|>"), "<|start|>user<|message|>Hello<|end|><|start|>assistant<|channel|>final<|message|>Hi there<|end|><|start|>user<|message|>How are you?<|end|><|start|>assistant<|channel|>analysis<|message|>");
    check("muse", rest("{%- set sys = namespace(parts=['You are a model']) -%}{{- '<|start|>assistant to=self<|message|>' -}}", false, "<|eot|>"), "<|start|>user<|message|>Hello<|eot|><|start|>assistant to=user<|message|>Hi there<|eot|><|start|>user<|message|>How are you?<|eot|><|start|>assistant to=user<|message|>");
    auto marked = [](const std::string& s) { std::string r; for (auto& [layout, x] : ChatFormat::called(s)) r += layout ? "{" + x + "}" : x; return r; };
    check("call", marked("<tool_call>\na<|im_end|></tool_call><tool_call>b\n</tool_call>") + marked("<tool_call>\na") + marked("Search: <tool_call>"), "{<tool_call>}\na<|im_end|></tool_call><tool_call>b\n{</tool_call>}{<tool_call>}\na{}Search: <tool_call>");
    std::printf(bad ? "%d failed\n" : "all passed\n", bad); return bad != 0;
}
