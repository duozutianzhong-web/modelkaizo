// Whether Qwen4 knows as well when to search the web if it is told about it the way its own encoder does: the functions in a message
// of their own, before the instructions, instead of everything in one message (which is in use, see chat_format.cpp).
//   search_layouts MODEL FOLDER RAM_GB [FIRST_QUESTION [HOW_MANY]]
// Prints a line for each question: whether it needs a search, the score in one message and with two (above 0: it searches), the
// question. FOLDER keeps what is read once, so that the questions can be asked in several runs. The two layouts are as good as each
// other if they make the same mistakes and the scores stay as far from 0.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "chat.h"
#include "platform.h"

using namespace mk;

namespace {
const struct { const char* text; bool need; } kQuestions[] = {
    {"日本の今の首相は誰？", true}, {"こんにちは", false}, {"明日の大阪の天気は？", true}, {"Pythonでフィボナッチ数列を書いて", false}, {"円ドルの為替レートは？", true}, {"三平方の定理を説明して", false}, {"Who is the CEO of Intel now?", true}, {"Write a short poem about the sea", false}, {"札幌市の人口は？", true}, {"退職の挨拶メールの例文を書いて", false}, {"おすすめの最新ノートPCを教えて", true}, {"「ありがとう」を英語とフランス語にして", false},
    {"What is the latest version of Node.js?", true}, {"What is 17 times 23?", false}, {"ふるさと納税の制度変更について教えて", true}, {"眠れないときはどうしたらいい？", false}, {"今年のノーベル物理学賞は誰？", true}, {"SQLで重複行を消す方法は？", false}, {"渋谷でおいしいラーメン屋を3つ教えて", true}, {"桃太郎のあらすじを教えて", false},
    {"How tall is the Eiffel Tower?", true}, {"Translate 'good morning' into Spanish", false}, {"新幹線の東京大阪間の料金は？", true}, {"俳句を一つ作って", false}, {"Did Arsenal win yesterday?", true}, {"Explain recursion to a child", false}, {"iPhoneの最新機種の値段は？", true}, {"この文を丁寧にして: 明日行けない", false}, {"村上春樹の一番新しい本は？", true}, {"元気が出る言葉をください", false}, {"What are the visa rules for Japanese visiting Vietnam?", true}, {"Reverse a string in JavaScript", false}};
}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) { std::printf("usage: search_layouts MODEL FOLDER RAM_GB [FIRST_QUESTION [HOW_MANY]]\n"); return 2; }
    const std::string folder = argv[2]; const size_t first = argc > 4 ? std::atoi(argv[4]) : 0, end = std::min(std::size(kQuestions), argc > 5 ? first + std::atoi(argv[5]) : std::size(kQuestions)); std::filesystem::create_directories(fs_path(folder));
    Options o; o.path = argv[1]; o.ram = uint64_t(std::atof(argv[3]) * double(1ull << 30)); o.context = 4096; const auto model = open_model(o); Model& m = *model; std::vector<float> lg(m.vocab_out());
    ChatFormat f[2]; for (auto& x : f) x = ChatFormat::of(m.ws->dir, m.tok);
    f[1].apart = 1; f[1].list_at = ChatFormat::AFTER; SearchNeed need(m, f[0]); need.learn(folder + "/search.json", folder + "/learn");
    const auto read = [&](State& s, ChatWriter& w) { w.flush(); for (size_t i = 0; i < w.tokens.size();) { const int k = (int)std::min(w.tokens.size() - i, (size_t)m.opt.max_batch); m.forward(s, &w.tokens[i], k, lg.data(), 0); m.accept(s, k); i += k; } w.tokens.clear(); };
    const auto file = [&](int l) { return folder + (l ? "/two" : "/one"); };
    for (int l = 0; l < 2; l++) if (!std::filesystem::exists(fs_path(file(l) + ".state", Vault()))) {
        ChatWriter w(m.tok, f[l].cut); w.add(f[l].open(0, std::string(ChatEngine::kUse) + "\n\nToday is Saturday, 2026-12-26.", ChatEngine::kFunctions), !f[l].apart); auto s = m.new_state(file(l), Vault()); read(*s, w); m.save(*s, file(l) + ".state", Vault());
    }
    double low[2] = {1e9, 1e9}, high[2] = {-1e9, -1e9}; int missed[2] = {}, needless[2] = {};
    for (size_t i = first; i < end; i++) {
        const auto& q = kQuestions[i]; std::printf("%d", q.need);
        for (int l = 0; l < 2; l++) {
            auto s = m.new_state(file(l), Vault()); m.load(*s, file(l) + ".state", Vault()); ChatWriter w(m.tok, f[l].cut); w.add(f[l].question(q.text, false, true)); w.add(f[l].answer(false)); read(*s, w); const double x = need.score(need.ask(*s, {}));
            std::printf(" %7.2f", x); if (q.need) { low[l] = std::min(low[l], x); missed[l] += x <= 0; } else { high[l] = std::max(high[l], x); needless[l] += x > 0; }
        }
        std::printf("  %s\n", q.text); std::fflush(stdout);
    }
    for (int l = 0; l < 2; l++) std::printf("%s: %d searches missed, %d needless; lowest score with need %.2f, highest without %.2f\n", l ? "two messages" : "one message ", missed[l], needless[l], low[l], high[l]);
}
