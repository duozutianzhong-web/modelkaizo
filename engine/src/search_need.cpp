#include "search_need.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <regex>
#include <span>
#include <sstream>
#include <utility>

#include "json.h"
#include "platform.h"

namespace mk {
namespace {
constexpr int kUndone = 16;  // tokens that can be taken back
struct Text { const char *ask, *yes, *no; };
const Text kProbes[] = {{"[検索が必要か: ", "はい", "いいえ"}, {"Does a correct answer need facts from the web? ", "Yes", "No"}, {"Web search needed: ", "yes", "no"}, {"検索の必要性: ", "必要", "不要"}, {"(検索: ", "要", "不要"}, {"[事実を間違えると困る質問か: ", "はい", "いいえ"}};
const Text kOwn[] = {{"[自分のことか、世の中のことか: ", "自分", "世"}, {"Personal matter or general knowledge? ", "Personal", "General"}};
const Text kOrder[] = {{"[ユーザーがこの操作を頼んだか: ", "はい", "いいえ"}, {"Did the user ask for this action? ", "Yes", "No"}};
const Text kMatters[] = {{"[ノートが答えに関係するか: ", "はい", "いいえ"}, {"Should the answer take this note into account? ", "Yes", "No"}};
struct Example { const char* text; bool need; };
const Example kExamples[] = {
    {"日本の今の首相は誰？", true}, {"こんにちは", false}, {"明日の大阪の天気は？", true}, {"Pythonでフィボナッチ数列を書いて", false}, {"円ドルの為替レートは？", true}, {"三平方の定理を説明して", false},
    {"Who is the CEO of Intel now?", true}, {"Write a short poem about the sea", false}, {"札幌市の人口は？", true}, {"退職の挨拶メールの例文を書いて", false}, {"おすすめの最新ノートPCを教えて", true}, {"「ありがとう」を英語とフランス語にして", false},
    {"What is the latest version of Node.js?", true}, {"What is 17 times 23?", false}, {"ふるさと納税の制度変更について教えて", true}, {"眠れないときはどうしたらいい？", false}, {"今年のノーベル物理学賞は誰？", true}, {"SQLで重複行を消す方法は？", false},
    {"渋谷でおいしいラーメン屋を3つ教えて", true}, {"桃太郎のあらすじを教えて", false},
    {"ドラえもんの声優と身長を教えて", true}, {"私のキャラのミオは17歳で内気です。どんな口調がいい？", false}, {"Who wrote Dune, and how old is Paul in it?", true}, {"シャーロック・ホームズ風の短い話を書いて", false}};
const Example kOfOwn[] = {
    {"歯医者の次の予約はいつ？", true}, {"日本で一番長い川は？", false}, {"傘をどこに置いた？", true}, {"傘の正しい干し方は？", false}, {"先月の電気代はいくらだった？", true}, {"電気代の平均はいくら？", false}, {"送別会の参加者の一覧を出して", true}, {"送別会の挨拶の例文を書いて", false},
    {"When did the plumber come?", true}, {"When did the Berlin Wall fall?", false}, {"テレビの保証はいつまで？", true}, {"おすすめのテレビは？", false}, {"家庭菜園の記録をまとめて", true}, {"トマトの育て方は？", false}, {"Where are the spare keys?", true}, {"Where is Machu Picchu?", false},
    {"読書会で決まった本の題名は？", true}, {"夏目漱石の代表作は？", false}, {"新しいエアコンの設定を見せて", true}, {"エアコンの仕組みを説明して", false}};
const Example kOfOrders[] = {
    {"ユーザーの言葉: 今日のノートに「牛乳を買う」と足して\nアプリの操作: 今日のノート「2026-03-02」に書き足す", true}, {"ユーザーの言葉: 会議メモを要約して\nアプリの操作: ノート「会議メモ」の言葉を書き換える", false},
    {"ユーザーの言葉: 古い下書きのノートはもう要らないから捨てて\nアプリの操作: ノート「下書き」を消す", true}, {"ユーザーの言葉: 猫の育て方を教えて\nアプリの操作: ノート「猫」を消す", false},
    {"ユーザーの言葉: 「旅行」を「京都旅行」に改名して\nアプリの操作: ノート「旅行」の名前か場所を変える", true}, {"ユーザーの言葉: 旅行の計画はどうなっている？\nアプリの操作: ノート「旅行」の名前か場所を変える", false},
    {"ユーザーの言葉: このノートの誤字を直して\nアプリの操作: いま開いているノート「報告書」の言葉を書き換える", true}, {"ユーザーの言葉: このノートの誤字を直して\nアプリの操作: ノート「家計簿」を消す", false},
    {"ユーザーの言葉: Tick milk on my shopping list\nアプリの操作: ノート「Shopping」のタスクの印を変える", true}, {"ユーザーの言葉: What is on my shopping list?\nアプリの操作: ノート「Shopping」のタスクの印を変える", false},
    {"ユーザーの言葉: さっきの変更を戻して\nアプリの操作: ノート「読書」への変更を元に戻す", true}, {"ユーザーの言葉: ありがとう、助かった\nアプリの操作: ノート「読書」への変更を元に戻す", false},
    {"アプリの提案: ノート「古いメモ」を消す\nユーザーの言葉: はい、お願いします\nアプリの操作: ノート「古いメモ」を消す", true}, {"アプリの提案: ノート「古いメモ」を消す\nユーザーの言葉: いや、そのままでいい\nアプリの操作: ノート「古いメモ」を消す", false},
    {"ユーザーの言葉: この調べた結果をノートに残しておいて\nアプリの操作: ノート「太陽光発電」を新しく作る", true}, {"ユーザーの言葉: 太陽光発電の仕組みは？\nアプリの操作: ノート「太陽光発電」を新しく作る", false},
    {"ユーザーの言葉: Set the status of the project note to done\nアプリの操作: ノート「Project」のプロパティを変える", true}, {"ユーザーの言葉: Is the project done?\nアプリの操作: ノート「Project」のプロパティを変える", false},
    {"ユーザーの言葉: 日記の「寒い」を「涼しい」に直しておいて\nアプリの操作: ノート「日記」の言葉を書き換える", true}, {"ユーザーの言葉: 日記には何を書いたっけ？\nアプリの操作: ノート「日記」を消す", false}};
const Example kOfMatters[] = {
    {"質問: 週末にジョギングを始めようと思う。どうかな？\nユーザーのノート: 右ひざを痛めている。走るのは医者に止められた。", true}, {"質問: ジョギングの語源は？\nユーザーのノート: 右ひざを痛めている。走るのは医者に止められた。", false},
    {"質問: ゆりの花を部屋に飾りたい\nユーザーのノート: 猫のミケ。ゆりは猫に毒なので家に置かない。", true}, {"質問: ゆりの絵を描くこつは？\nユーザーのノート: 庭のゆりに水をやった。", false},
    {"質問: 母の日に紅茶を贈るのはどう？\nユーザーのノート: 母は紅茶を飲まない。コーヒーが好き。", true}, {"質問: 紅茶とコーヒーのカフェインの量は？\nユーザーのノート: 紅茶を2缶買った。", false},
    {"質問: 本棚を買おうか迷っている\nユーザーのノート: 部屋の寸法。本棚を置けるのは幅80cmまで。", true}, {"質問: 本棚という漢字の読み方は？\nユーザーのノート: 部屋の寸法。本棚を置けるのは幅80cmまで。", false},
    {"質問: Should I book the early flight to Oslo?\nユーザーのノート: Oslo trip: the meeting starts at 15:00, budget 300 euros.", true}, {"質問: How high is the Oslo opera house?\nユーザーのノート: Oslo trip: the meeting starts at 15:00, budget 300 euros.", false},
    {"質問: ギターの練習、今日は何をしようかな\nユーザーのノート: ギターの練習表。月曜は音階、火曜は和音。", true}, {"質問: ギターを発明したのは誰？\nユーザーのノート: ギターの練習表。月曜は音階、火曜は和音。", false},
    {"質問: 自転車で通勤しようと思う\nユーザーのノート: 会社の決まり。自転車での通勤は届け出がいる。", true}, {"質問: 自転車の絵文字を教えて\nユーザーのノート: 会社の決まり。自転車での通勤は届け出がいる。", false},
    {"質問: カーテンを洗濯機で洗っても大丈夫？\nユーザーのノート: カーテンは店に出す。家で洗うと縮むと言われた。", true}, {"質問: カーテンを英語で何と言う？\nユーザーのノート: カーテンは店に出す。家で洗うと縮むと言われた。", false}};
}  // namespace

SearchNeed::SearchNeed(Model& m, const ChatFormat& f, What what) : m_(m), f_(f), what_(what) {
    for (const Text& t : what == MATTERS ? std::span<const Text>(kMatters) : what == ORDER ? std::span<const Text>(kOrder) : what == OWN_LIFE ? std::span<const Text>(kOwn) : std::span<const Text>(kProbes)) { const auto yes = m.tok.encode(t.yes), no = m.tok.encode(t.no); if (!yes.empty() && !no.empty() && yes[0] != no[0]) probes_.push_back({m.tok.encode(t.ask), yes[0], no[0]}); }
}

std::vector<int> SearchNeed::aside(size_t i, const std::vector<int>& before) const {
    auto t = before; t.insert(t.end(), probes_[i].tokens.begin(), probes_[i].tokens.end()); if ((int)t.size() > kUndone) t.erase(t.begin(), t.end() - kUndone); return t;
}
void SearchNeed::add_to(Along& a, const std::vector<int>& before) const { if (known_ && able_) for (size_t i = 0; i < probes_.size(); i++) if (weight_[i]) a.asides.push_back(aside(i, before)); }
std::vector<float> SearchNeed::ask(State& s, const std::vector<int>& before) {
    std::vector<float> r, lg(m_.vocab_out());
    for (size_t i = 0; i < probes_.size(); i++) {
        if (known_ && !weight_[i]) { r.push_back(0); continue; }
        const auto t = aside(i, before);
        if (along && !along->answers.empty()) if (const auto x = std::find(along->asides.begin(), along->asides.end(), t); x != along->asides.end()) { const float* l = &along->answers[size_t(x - along->asides.begin()) * lg.size()]; r.push_back(l[probes_[i].yes] - l[probes_[i].no]); continue; }
        m_.forward(s, t.data(), (int)t.size(), lg.data(), 1); m_.accept(s, 0); r.push_back(lg[probes_[i].yes] - lg[probes_[i].no]);
    }
    if (std::getenv("MK_DEBUG_SEARCH")) { for (float x : r) std::fprintf(stderr, "%.2f ", x); std::fprintf(stderr, "-> %.2f\n", known_ ? score(r) : 0.0); }
    return r;
}
std::string SearchNeed::passage(const std::string& question, const std::string& text) { return "質問: " + question + "\nユーザーのノート: " + text; }
bool SearchNeed::alone(const std::string& question) {
    Model::Brief st(m_); ChatWriter w(m_.tok); w.add(f_.open(0)); w.add(f_.question(question, false, true)); w.add(f_.answer(false)); w.flush(); std::vector<float> lg(m_.vocab_out());
    for (size_t i = 0; i < w.tokens.size();) { const int k = (int)std::min(w.tokens.size() - i, (size_t)std::min(m_.opt.max_batch, Model::kBrief / 4)); m_.forward(*st, &w.tokens[i], k, lg.data(), 0); m_.accept(*st, k); i += k; }
    if (what_ != ORDER || !known_ || !able_ || !lean_) return (*this)(*st, {}, question);
    return score(ask(*st, {})) + lean_ * leans(question) > 0;
}
int SearchNeed::leans(const std::string& wish) {
    static const std::string his = "ユーザーの言葉: ", act = "\nアプリの操作: "; const size_t a = wish.find(his), e = wish.rfind(act); if (a == wish.npos || e == wish.npos || e < a) return 0;
    const std::string words = wish.substr(a + his.size(), e - a - his.size()), deed = wish.substr(e + act.size()); const int way = sounds(words); if (way <= 0) return way;
    if (deed.ends_with("」を消す")) return 0;
    if (!deed.ends_with("の中身の一部を変える") || !deed.starts_with("ノート「")) return way;  // the one that is open, or today's
    const size_t from = std::strlen("ノート「"), to = deed.rfind("」"); return to > from && to != deed.npos && words.find(deed.substr(from, to - from)) != words.npos ? way : 0;
}
int SearchNeed::sounds(const std::string& words) {
    size_t end = words.size(); for (bool more = true; more && end;) { more = false; for (const char* c : {" ", "\n", "\r", "\t", "　", "。", "！", "!", "."}) if (const std::string x = c; end >= x.size() && words.compare(end - x.size(), x.size(), x) == 0) { end -= x.size(); more = true; } }
    size_t from = end > 150 ? end - 150 : 0; while (from < end && ((unsigned char)words[from] & 0xC0) == 0x80) from++;
    const std::string s = words.substr(from, end - from);
    static const std::string verb = "(変え|替え|換え|直し|外し|消し|削っ|削除し|除い|減らし|増やし|ずらし|移し|入れ|取っ|戻し|訂正し|修正し|変更し|更新し|追加し|足し|加え|書い|付け|つけ|チェックし|(に|へ|と|く)し)";
    static const std::regex order(verb + "(て|といて|とい|ておいて|ちゃって)((もらえ(る|ます|ない|ません)|もらって(も)?(いい|良い)|くれ(る|ます|ない|ません)?|(いただけ|頂け)(る|ます|ない|ません)|(ください|下さい)(ませんか|ますか)?)(です|でしょう)?(か)?(？|[?])?|ほしい(です)?|欲しい(です)?|ね|よ|(、)?お願い(します|できますか？?)?|(、)?頼む)?$|(変更|訂正|修正|削除|更新|追加)(で|を|して)?(、)?(お願い|頼む|よろしく)?(します)?$");
    static const std::regex stay("(そのまま|変え(ない|なく)|直さ(ない|なく)|消さ(ない|なく)|触ら(ない|なく)|書き換え(ない|なく)|変更し(ない|なく))"), asks("([?]|？|っけ|かな|だろう|でしょう|ですか|ますか)$");
    static const std::regex tell("(見せ|教え|聞かせ|読ん|訳し|要約し|まとめ|説明し|調べ|探し|考え|比べ)て(ください|下さい|くれ|ほしい|欲しい|ね|よ)?$"), leave("(そのまま|今のまま)(に|で)");
    const size_t last = std::max({s.rfind("、") + 1, s.rfind("。") + 1, size_t(0)});  // the last part of the sentence
    if (std::regex_search(s, order) && !std::regex_search(s.substr(last), leave)) return 1;
    return std::regex_search(s, asks) || std::regex_search(s, tell) || std::regex_search(s, stay) ? -1 : 0;
}
bool SearchNeed::own_text(const std::string& question) {
    std::string q; for (char c : question) q += c >= 'A' && c <= 'Z' ? char(c + 32) : c;
    auto has = [](const std::string& s, std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&](const char* w) { return s.find(w) != std::string::npos; }); };
    if (has(q, {"本当", "事実", "正しい", "誰の", "出典", "true", "correct", "who said", "source", "fact"})) return false;  // whether it holds is a matter of facts
    if (has(q, {"貼った文", "貼り付けた", "次の文", "以下の文", "この文章", "下の文", "i pasted", "following text", "following passage", "text below", "passage below"})) return true;
    // A quotation with whole sentences; titles are quoted, too.
    for (auto& [open, close] : {std::pair<const char*, const char*>{"「", "」"}, {"\"", "\""}, {"“", "”"}}) for (size_t a = q.find(open), e; a != std::string::npos; a = q.find(open, e)) {
        a += std::string(open).size(); e = q.find(close, a); if (e == std::string::npos) break;
        if (const std::string in = q.substr(a, e - a); in.size() > 40 && has(in, {"。", ", ", ". ", ",", "."})) return true;
        e += std::string(close).size();
    }
    return false;
}
bool SearchNeed::by_words(const std::string& question) {
    std::string q = " "; for (char c : question.substr(0, 600)) q += c >= 'A' && c <= 'Z' ? char(c + 32) : c;
    auto has = [&](std::initializer_list<const char*> l) { int n = 0; for (const char* w : l) n += q.find(w) != std::string::npos; return n; };
    const int now = has({"最新", "最近", "今の", "今年", "今日", "明日", "昨日", "来年", "去年", "現在", "今いくら", "次の", "直近", "前回", "ニュース", "天気", "発売", "優勝", " latest", " current", " today", " tomorrow", " now", " news", " this year", " recent", " weather"});
    const int facts = has({"誰", "だれ", "いつ", "いくら", "どこ", "何人", "価格", "値段", "料金", "人口", "社長", "大統領", "首相", "おすすめ", "制度", "法律", "期限", "バージョン", "版", "声優", "作者", "監督", "身長", "誕生日", "プロフィール", " who ", " when ", " where ", " price", " cost", " population", " version", " ceo", " president", " voices ", " author"});
    const int own = has({"書いて", "作って", "考えて", "翻訳", "にして", "要約", "計算", "説明して", "コード", "例文", "意味", "とは", "あらすじ", "書き方", "励まして", "話をして", "こんにちは", "ありがとう", "あなた", " write ", " translate", " explain", " calculate", " thank", " hello", " code"});
    return 2 * now + facts > 2 * own;
}
double SearchNeed::score(const std::vector<float>& a) const { double s = -limit_; for (size_t i = 0; i < a.size(); i++) s += weight_[i] * a[i]; return s; }

void SearchNeed::learn(const std::string& file, const std::function<bool()>& first) {
    const bool own = what_ == OWN_LIFE, facts = what_ == FACTS; const auto examples = own ? std::span<const Example>(kOfOwn) : facts ? std::span<const Example>(kExamples) : what_ == MATTERS ? std::span<const Example>(kOfMatters) : std::span<const Example>(kOfOrders);
    // Found on 78 other questions: it is wrong about one of the 39 own ones and one of the rest. To send an own one is worse than not to search.
    // Of 53 about films, the weather and the like those of today look more like the own life than they are.
    if (own && m_.name.rfind("Qwen4-35B", 0) == 0 && probes_.size() == std::size(kOwn)) { weight_ = {1, 1}; limit_ = -3.6; clear_ = 3.6; known_ = able_ = true; return; }
    // What learn() found on the examples above; learning it takes this large model a minute, which would be spent on the first change of a note, or the first question that one fits.
    if (what_ == ORDER && m_.name.rfind("Qwen4-35B", 0) == 0 && probes_.size() == std::size(kOrder)) { weight_ = {2.8, 1.7}; limit_ = 8.7; lean_ = 3; known_ = able_ = true; return; }
    if (what_ == MATTERS && m_.name.rfind("Qwen4-35B", 0) == 0 && probes_.size() == std::size(kMatters)) { weight_ = {2.55, 1.88}; limit_ = 5.9; clear_ = 1.2; known_ = able_ = true; return; }
    // Found on 62 questions for this model. Of 100 others it then searched for 49 of the 50 that need it, many about characters, works and
    // products, and for 3 of the rest; the first two alone found 33.
    if (facts && m_.name.rfind("Qwen4-35B", 0) == 0 && probes_.size() == std::size(kProbes)) { weight_ = {1, 0, 0, 0, 1, 1}; limit_ = -2.5; known_ = able_ = true; return; }
    const std::string id = m_.name + " " + std::to_string(m_.vocab_out()) + " " + std::to_string(probes_.size()) + " " + std::to_string(m_.ws->mark()) + " 4";  // several models can have one name. The last: of the layout they were asked in
    const auto keep = [&](const Json& j) { const std::string s = j.dump(); try { { File f; f.create(file + ".tmp"); f.write_at(s.data(), s.size(), 0); } replace_file(file + ".tmp", file); } catch (const std::exception& e) { std::error_code ec; std::filesystem::remove(fs_path(file + ".tmp"), ec); std::fprintf(stderr, "%s\n", e.what()); } };  // then it is learned again at the next start
    try {
        std::ifstream f(fs_path(file)); std::stringstream s; s << f.rdbuf(); const Json j = Json::parse(s.str());
        if (const Json* w = j.find("weights"); w && j.str("model") == id) { weight_.clear(); for (const Json& x : w->a) weight_.push_back(x.n); limit_ = j.num("limit"); clear_ = j.num("clear"); able_ = j.find("able") && j.find("able")->b; known_ = weight_.size() == probes_.size(); if (known_) return; }
        if (const Json* l = j.find("seen"); l && seen_.empty() && j.str("model") == id) { for (const Json& x : l->a) { std::vector<float> r; for (const Json& y : x.a) r.push_back((float)y.n); if (r.size() != probes_.size() || seen_.size() == examples.size()) { seen_.clear(); break; } seen_.push_back(std::move(r)); } put_off_ = !seen_.empty(); }
    } catch (const std::exception&) {}
    // The examples stand in one conversation; each gets a word for an answer.
    Model::Brief st(m_); ChatWriter w(m_.tok); w.add(f_.open(0)); std::vector<float> lg(m_.vocab_out()); auto& a = seen_; weight_.clear();
    auto read = [&] { for (size_t i = 0; i < w.tokens.size();) { const int k = (int)std::min(w.tokens.size() - i, (size_t)std::min(m_.opt.max_batch, Model::kBrief / 4)); m_.forward(*st, &w.tokens[i], k, lg.data(), 0); m_.accept(*st, k); i += k; } w.tokens.clear(); };
    struct Watch { Model& m; std::function<void(double)> was; bool stopped = false; ~Watch() { m.on_layer = was; if (stopped) m.halt = false; } } watch{m_, m_.on_layer};
    if (first) m_.on_layer = [&](double part) { if (watch.was) watch.was(part); if (!watch.stopped && first()) watch.stopped = m_.halt = true; };  // the pass ends before its next layer
    double kept = now_s();
    const auto so_far = [&] { Json l = Json::array(); for (auto& x : a) { Json r = Json::array(); for (float y : x) r.a.push_back(y); l.a.push_back(r); } keep(Json::object({{"model", id}, {"seen", l}})); kept = now_s(); };
    try {
        for (size_t i = 0; i < examples.size(); i++) {
            w.add(f_.question(examples[i].text, false, !i)); w.add(f_.answer(false)); w.flush();
            if (i >= a.size()) { read(); a.push_back(ask(*st, {})); if (now_s() - kept > 10) so_far(); }
            w.text(f_.lead + "OK"); w.layout(f_.reply_b);
        }
    } catch (const std::exception&) { if (!watch.stopped) throw; put_off_ = true; if (!a.empty()) so_far(); return; }
    // Each question counts as much as it tells the two groups apart.
    const size_t n = a.size(); weight_.assign(probes_.size(), 0); auto scores = [&](bool need) { std::vector<double> r; for (size_t i = 0; i < n; i++) if (examples[i].need == need) r.push_back(score(a[i])); return r; };
    for (size_t p = 0; p < probes_.size(); p++) {
        double mean[2] = {}, var = 0; for (size_t i = 0; i < n; i++) mean[examples[i].need] += a[i][p] * 2.0 / double(n);
        for (size_t i = 0; i < n; i++) var += (a[i][p] - mean[examples[i].need]) * (a[i][p] - mean[examples[i].need]) / double(n);
        const double gap = mean[1] - mean[0]; if (gap / std::sqrt(var + 1e-6) > 1) weight_[p] = gap / (var + 0.1);
    }
    // The limit with the fewest mistakes on the examples, in the middle of its gap. To search once too often does less harm than to miss it, and to send an own question is worse than to keep another in, and to change a note unasked is worst.
    limit_ = 0; auto yes = scores(true), no = scores(false); std::vector<double> all = yes; all.insert(all.end(), no.begin(), no.end()); std::sort(all.begin(), all.end()); double best = 1e9, at = 0;
    for (size_t i = 0; i + 1 < all.size(); i++) { const double c = (all[i] + all[i + 1]) / 2; double bad = 0; for (double x : yes) bad += (own ? 3 : facts ? 1.5 : 1) * (x <= c); for (double x : no) bad += (facts || own ? 1 : 3) * (x > c); bad -= 1e-3 * std::min(1.0, all[i + 1] - all[i]); if (bad < best) { best = bad; at = c; } }
    double middle = 0; for (double x : all) middle += x / double(all.size()); limit_ = at; clear_ = std::max(0.0, middle - at); known_ = true; able_ = best < 3;
    if (std::getenv("MK_DEBUG_SEARCH")) { std::fprintf(stderr, "weights"); for (double x : weight_) std::fprintf(stderr, " %.3f", x); std::fprintf(stderr, ", limit %.2f, cost of mistakes %.1f\n", limit_, best); }
    Json ws = Json::array(); for (double x : weight_) ws.a.push_back(x); keep(Json::object({{"model", id}, {"weights", ws}, {"limit", limit_}, {"clear", clear_}, {"able", able_}})); a.clear();
}

}  // namespace mk
