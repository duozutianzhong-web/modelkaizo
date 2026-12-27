#include "not_to_eat.h"
#include <algorithm>
#include <cstring>
#include <regex>
#include <utility>
namespace mk {
// The eight of the Japanese rules for labels. names: the food itself. made: always has it. usual: has it unless somebody took care.
struct Known { const char *name, *names, *made, *usual; };
static const Known kKnown[] = {
    {"えび", "えび|エビ|海老|蝦|シュリンプ|shrimp|prawn|scampi", "トムヤムクン|ブラックタイガー|バナメイ|ロブスター|天むす", "海鮮|シーフード|パエリア|八宝菜|ちゃんぽん|かき揚げ|天丼|天ぷら|生春巻き|パッタイ|ブイヤベース|キムチ|甲殻類|せんべい|seafood|paella|pad thai|kimchi"},
    {"かに", "かに|カニ|ガニ|蟹|crab", "ズワイ|タラバ|天津飯", "海鮮|シーフード|パエリア|ブイヤベース|甲殻類|かまぼこ|seafood|paella"},
    {"くるみ", "くるみ|クルミ|胡桃|ウォルナット|walnut", "バクラヴァ|ゆべし|baklava", "ナッツ|ブラウニー|グラノーラ|パウンドケーキ|ペスト|nuts|brownie|granola"},
    {"小麦", "小麦|薄力粉|強力粉|中力粉|wheat", "うどん|そうめん|素麺|ひやむぎ|冷麦|パン|パスタ|スパゲ|ペンネ|マカロニ|ラーメン|ラザニア|中華麺|焼きそば|中華そば|沖縄そば|ちゃんぽん|グラタン|餃子|ピザ|ケーキ|クッキー|ビスケット|クラッカー|ドーナツ|ワッフル|クレープ|マフィン|スコーン|ベーグル|トースト|サンド|バーガー|天ぷら|フライ|とんかつ|カツ|お好み焼|たこ焼|肉まん|カステラ|まんじゅう|饅頭|どら焼き|たい焼き|シュークリーム|クスクス|お麩|パイ|ルー|"
             "bread|pasta|noodle|pizza|cake|cookie|biscuit|cracker|pancake|waffle|muffin|toast|sandwich|burger|dumpling|tempura|couscous|\\bpie\\b", "醤油|しょうゆ|しょう油|唐揚げ|から揚げ|カレー|シチュー|ハンバーグ|春巻き|コロッケ|そば|麩|コーンフレーク|チョコ|ソーセージ|味噌|soy sauce|curry|stew|sausage|cereal|beer"},
    {"そば", "そば|蕎麦|ソバ|buckwheat|soba", "十割|二八", "ガレット|冷麺|galette"},
    {"卵", "卵|玉子|たまご|タマゴ|エッグ|egg", "オムレツ|オムライス|オムそば|マヨ|目玉焼き|茶碗蒸し|茶わん蒸し|プリン|カステラ|だし巻|伊達巻|親子丼|カツ丼|かつ丼|かに玉|天津飯|フレンチトースト|メレンゲ|カスタード|キッシュ|ニラ玉|月見|シフォン|タルタル|カルボナーラ|シュークリーム|どら焼き|マカロン|omelet|mayo|meringue|custard|quiche|carbonara", "ケーキ|クッキー|ドーナツ|マフィン|ワッフル|クレープ|ハンバーグ|天ぷら|フライ|とんかつ|唐揚げ|から揚げ|アイス|ラーメン|中華麺|お好み焼|たこ焼|おでん|練り物|かまぼこ|ちくわ|はんぺん|すき焼き|パン|サンド|cake|cookie|pancake|waffle|muffin|mousse"},
    {"乳", "牛乳|乳製品|ミルク|粉乳|練乳|milk|dairy", "チーズ|バター|ヨーグルト|生クリーム|ホイップ|アイスクリーム|ソフトクリーム|クリームシチュー|グラタン|ドリア|ラテ|カフェオレ|ホワイトソース|ピザ|ラッシー|パンナコッタ|ティラミス|チャウダー|ポタージュ|カルボナーラ|プリン|キッシュ|フォンデュ|ラザニア|cheese|butter|yogh?urt|cream|latte|pizza|lasagn", "ケーキ|クッキー|パン|チョコ|アイス|カレー|シチュー|ハンバーグ|マフィン|ドーナツ|キャラメル|オムレツ|サンド|cake|cookie|bread|chocolate|pancake"},
    {"落花生", "落花生|ピーナッツ|ピーナツ|南京豆|peanut", "ジーマーミ", "坦々麺|担々麺|担担麺|棒棒鶏|バンバンジー|サテ|ガドガド|パッタイ|柿の種|生春巻き|ナッツ|グラノーラ|satay|pad thai|nuts|granola"}};
static const Known* known_as(const std::string& s) { for (const Known& k : kKnown) if (std::regex_search(s, std::regex(k.names, std::regex::icase))) return &k; return s == "乳" ? &kKnown[6] : nullptr; }
static bool ends(const std::string& s, std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&](auto x) { return s.ends_with(x); }); }

NotToEat NotToEat::of(const std::string& passages) {
    static const std::regex here("アレルギ|食べられな|食べられませ|食べてはいけな|食べてはだめ|食べちゃだめ|食事制限|allerg|intoleran", std::regex::icase), none("アレルギ(?:ー)?(は|が|も)?(特に)?(な(い|し|く)|無|ありませ|治)|no (known )?allerg", std::regex::icase), kind("(の|に|で|が|は|を|も)?(重い|軽い|強い|食物)?$");
    NotToEat r; std::string line; const auto add = [&](std::string w) {
        for (;;) { const size_t n = w.size(); for (const char* x : {" ", "　", "「", "」", "-", "*", ":", "：", "[", "]", "（", "）", "(", ")", "#"}) { const size_t k = std::strlen(x); while (w.starts_with(x)) w.erase(0, k); while (w.ends_with(x)) w.erase(w.size() - k); } if (w.size() == n) break; }
        const Known* k = known_as(w); const std::string name = k ? k->name : w; if (name.size() < 2 || name.size() > 45 || std::any_of(r.foods_.begin(), r.foods_.end(), [&](auto& f) { return f.name == name; })) return; r.foods_.push_back({name, k});
    };
    const auto look = [&] {
        std::string s = std::exchange(line, ""); std::smatch m; if (!std::regex_search(s, m, here) || std::regex_search(s, none)) return; if (const size_t t = s.rfind("  ", m.position()); t != s.npos) s.erase(0, t + 2), std::regex_search(s, m, here);  // a heading before it, on one line in a passage
        const size_t p = m.position(), q = p + m.length(); std::string of = s.substr(0, p); const std::string after = s.substr(q);
        const size_t mark = std::min(after.find(":"), after.find("：")); std::smatch e;
        if (static const std::regex to("^(ic|y|ies|ce|t)?\\s*(to|:)\\s*([a-z ,]+)", std::regex::icase); std::regex_search(after, e, to)) of = e[3].str();
        else if (mark != after.npos && mark < 10) of = after.substr(mark + (after[mark] == ':' ? 1 : 3)); else { if (const size_t t = of.rfind("は"); t != of.npos && t + 3 < of.size() && after.find("は") == after.npos) of.erase(0, t + 3); if (const size_t t = std::max(of.rfind(":") + 1, of.rfind("：") == of.npos ? 0 : of.rfind("：") + 3); t && t < of.size()) of.erase(0, t); }
        for (std::string l; !of.ends_with("かに") && std::regex_search(of, e, kind) && e.length() && (l = of.substr(0, e.position())) != of;) of = l;
        if (r.said_.empty()) { r.said_ = s; while (!r.said_.empty() && std::strchr(" -*#\t", r.said_[0])) r.said_.erase(0, 1); if (r.said_.ends_with("。")) r.said_.erase(r.said_.size() - 3); }
        static const std::regex whose("(妻|夫|母|父|祖母|祖父|兄|弟|姉|妹|息子|娘|子ども|子供|孫|彼女|彼氏|友人|友達|同僚|上司|[^\\s、。「」はがの]{1,24}(さん|くん|ちゃん))(さん|の[^\\s、。はが]{1,24})?(は|が|に|の|には|も)"); if (std::smatch w; r.whose_.empty() && std::regex_search(s, w, whose) && (size_t)w.position() < p) r.whose_ = w[1].str();
        static const std::regex apart("、|，|・|,|/|と(?!う)|や| and | or |または|及び"); for (std::sregex_token_iterator i(of.begin(), of.end(), apart, -1), z; i != z; ++i) add(i->str());
    };
    for (size_t i = 0; i < std::min<size_t>(passages.size(), 20000); i++) { if (passages[i] != '\n') line += passages[i]; if (passages[i] == '\n' || line.ends_with("。")) look(); } look();
    if (r.foods_.size() > 12) r.foods_.resize(12); return r;
}
bool NotToEat::only_knows(const std::string& question) {
    static const std::regex known("歴史|由来|語源|起源|発祥|意味|とは|文化|産地|生産|栄養|成分|カロリー|見分け|見方|数え方|育て|栽培|漢字|読み方|書き方|英語で|値段|価格|相場|なぜ|どうして|いつから|いつごろ|どこの国|どこから来|違いは|賞味期限|消費期限|保存|\\b(history|origin|meaning|etymology|calories|nutrition|price|why|grow|store)\\b", std::regex::icase),
        eats("食べたい|食べよう|食べる|食べて|食べられ|作ろう|作りたい|作る|おすすめ|お勧め|献立|頼|注文|飲みたい|どうかな|どう思|にしよう|何がいい|何にし|大丈夫|平気|\\b(eat|cook|order|recommend|dinner|lunch|breakfast)\\b", std::regex::icase);
    return std::regex_search(question, known) && !std::regex_search(question, eats);
}
void NotToEat::ask(const std::string& question) {
    static const std::regex for_others("(友達|友人|客|ゲスト|来客|妻|夫|母|父|祖母|祖父|兄|弟|姉|妹|息子|娘|子ども|子供|孫|彼女|彼氏|同僚|上司|先生|隣)(さん|たち|様)?(用|向け|のため|だけ|に(だけ)?(、)?(?:(?!。|は)[^\\n]){0,45}(出|作|あげ|贈|渡|ごちそう|振る舞|ふるま))|\\bfor (my |our |a |the )?(guests?|friends?|mother|father|wife|husband|sister|brother|son|daughter)\\b"), all("家族|みんな|皆|一緒|全員|うち|我が家|family|together|\\bus\\b");
    if (!whose_.empty()) only_tell_ = question.find(whose_) == question.npos && !std::regex_search(question, all); else only_tell_ = std::regex_search(question, for_others) && !std::regex_search(question, all);
}
std::string NotToEat::opening(int number, bool japanese) { return said_first_ = first(number, japanese); }
std::string NotToEat::first(int number, bool japanese) const {
    std::string l; for (auto& f : foods_) l += (l.empty() ? "" : japanese ? "、" : ", ") + f.name; const std::string mark = " [" + std::to_string(number) + "]", said = said_.size() > 240 ? "" : said_;
    if (only_tell_ && japanese) return (said.empty() ? "ノートにアレルギーのことが書いてあります" : "ノートに「" + said + "」とあります") + mark + "。" + (whose_.empty() ? "ご自分も" : whose_ + "も") + "食べるなら、" + l + "と、" + l + "が少しでも入るものは出せません。";
    if (only_tell_) return (said.empty() ? "Your notes tell of an allergy" : "Your notes say \"" + said + "\"") + mark + ". Whoever has it must not be given " + l + " or any dish with even a little of it.";
    if (japanese) return (said.empty() ? "ノートにアレルギーのことが書いてあります" : "ノートに「" + said + "」とあります") + mark + "。" + l + "そのものと、" + l + "が少しでも入るものは、どんな名前の料理でも食べられません。";
    return (said.empty() ? "Your notes tell of an allergy" : "Your notes say \"" + said + "\"") + mark + ". Neither " + l + " nor any dish with even a little of it may be eaten, whatever it is called.";
}
// Whether what stands behind the name takes it away again: そば以外, 小麦を使わない, 年越しそばは避けて.
static bool warned(const std::string& behind) {
    static const std::regex near("^(粉|製品|の実|成分|由来)?(アレルギ|のアレルギ|以外|の代わり|の代用|ではな|でな|と違|なし|無し|抜き|不使用|フリー|ゼロ|-free| free| allerg| intoler|(製品)?(を|は|が|も|や(?:(?!。|、)[^\n]){1,36}(を|は|が))?(まったく|全く|一切|少しも)?(使わ|使っていな|使用しな|使用せ|含ま|入ら|入れな|入れず|入っていな|不使用|避け))"),
        later("食べられ(な|ま)|食べな(い|く)で|食べてはいけ|食べないよう|食べちゃ|避け|控え|やめ(て|ま|と|た方)|外し|外す|不可|NG|ダメ|だめ|危険|厳し|使えな|使えま|できません|できない|入っていない|含まれていない|書かれていない|入っているので|入っているため|含むので|含むため|入るので|\\b(avoid|not|never|don't|cannot|can't|without|instead of|contains?|unsafe)\\b", std::regex::icase);
    return std::regex_search(behind, near) || std::regex_search(behind, later);
}
struct Found { size_t at; std::string word; };
static std::vector<Found> in(const std::string& s, const std::string& words) {
    std::vector<Found> r; const std::regex x(words, std::regex::icase); for (std::sregex_iterator i(s.begin(), s.end(), x), z; i != z; ++i) {
        const std::string w = i->str(), b = s.substr(0, i->position()), a = s.substr(i->position() + w.size()); if (w.empty()) continue;
        // The same signs in another word.
        if (w == "かに" && !b.empty() && !(ends(b, {"の", "と", "、", "・", "「", "（", "(", " ", "　", "*", "は", "\n", "："}) && !ends(b, {"ほの"}))) continue;
        if ((w == "そば" || w == "ソバ") && (ends(b, {"焼き", "焼", "中華", "沖縄", "ソーキ", "油", "まぜ"}) || (ends(b, {"の", "すぐ"}) && (a.starts_with("にい") || a.starts_with("にあ") || a.starts_with("に置") || a.starts_with("に座"))) || a.starts_with("かす"))) continue;
        if (w == "えび" && a.starts_with("す")) continue; if (w == "卵" && ends(b, {"魚"})) continue;
        if (w == "パン" && (ends(b, {"フライ", "ジャ", "シャン", "ル"}) || a.starts_with("プキン") || a.starts_with("チ") || a.starts_with("ツ") || a.starts_with("ナコッタ") || a.starts_with("フ"))) continue;
        if (w == "フライ" && (a.starts_with("パン") || a.starts_with("ドポテト") || a.starts_with("ト"))) continue;
        if (w == "ルー" && (!ends(b, {"カレー", "シチュー", "の", "、", "ハヤシ"}) || a.starts_with("ツ"))) continue; if (w == "パイ" && (a.starts_with("ナ") || a.starts_with("プ") || a.starts_with("ン") || ends(b, {"ス"}))) continue; if (w == "カツ" && a.starts_with("オ")) continue; if (w == "サンド" && ends(b, {"ア"})) continue;
        if ((w == "バター" || w == "ミルク" || w == "ヨーグルト" || w == "チーズ" || w == "生クリーム") && ends(b, {"ピーナッツ", "ピーナツ", "アーモンド", "ココナッツ", "カカオ", "ココア", "シア", "ひまわりの種", "ナッツ", "オーツ", "ライス", "豆乳", "ヴィーガン", "豆乳の"})) continue;
        if (w == "ラテ" && !a.empty() && a.starts_with("ン")) continue; if (w == "ナッツ" && ends(b, {"ココ", "ピー", "ドー"})) continue; if (w == "麩" && ends(b, {"お"})) continue;
        if ((unsigned char)w[0] < 0x80 && w != "pie" && !b.empty() && std::isalpha((unsigned char)b.back())) continue;
        r.push_back({(size_t)i->position(), w});
    }
    return r;
}
static bool without(const std::string& s, const Known& k) { static const std::regex rice("米粉|グルテンフリー|ライスヌードル|ビーフン|gluten.?free"), plant("豆乳|ココナッツ|植物性|ヴィーガン|dairy.?free|vegan"); return std::regex_search(s, std::regex(std::string("(") + (std::string(k.name) == "乳" ? "乳|" : "") + k.names + ")(粉|製品|成分)?(を|は|が)?(まったく|全く|一切)?(使わ|使っていな|不使用|なし|無し|抜き|フリー|含まな|入っていな|-free)", std::regex::icase)) || (std::string(k.name) == "小麦" && std::regex_search(s, rice)) || (std::string(k.name) == "乳" && std::regex_search(s, plant)); }
std::vector<std::string> NotToEat::offers(const std::string& s) const {
    std::vector<std::string> r; for (auto& f : foods_) {
        const Known* k = (const Known*)f.known; if (!k) { for (size_t p = 0; (p = s.find(f.name, p)) != s.npos; p += f.name.size()) if (!warned(s.substr(p + f.name.size()))) { r.push_back(f.name); break; } continue; }
        for (auto& x : in(s, k->names)) if (!warned(s.substr(x.at + x.word.size()))) r.push_back(x.word);
        if (!without(s, *k)) for (auto& x : in(s, k->made)) if (!warned(s.substr(x.at + x.word.size()))) r.push_back(x.word);
    }
    return r;
}
void NotToEat::usual_in(const std::string& s) {
    for (auto& f : foods_) if (const Known* k = (const Known*)f.known) for (const char* l : {k->usual, k->made}) if (l == k->usual || without(s, *k)) for (auto& x : in(s, l)) if (!(std::string(k->name) == "小麦" && x.word == "そば" && s.find("十割") != s.npos) && !warned(s.substr(x.at + x.word.size())) && std::none_of(usual_.begin(), usual_.end(), [&](auto& y) { return y.first == x.word && y.second == f.name; }) && usual_.size() < 12) usual_.push_back({x.word, f.name});
}
// How high a line stands: a heading over a numbered or bold one, that over a point, and a point over what is set in below it. Text: 99.
static size_t rank(const std::string& u) {
    const size_t in_by = u.find_first_not_of(" \t"); if (in_by == u.npos) return 99; const std::string s = u.substr(in_by); if (s[0] == '#') return 0;
    size_t d = 0; while (d < s.size() && std::isdigit((unsigned char)s[d])) d++; if (s.starts_with("**") || (d && d < 3 && (s.compare(d, 1, ".") == 0 || s.compare(d, 1, ")") == 0))) return 1 + in_by;
    return s.starts_with("- ") || s.starts_with("* ") || s.starts_with("・") || s.starts_with("• ") ? 2 + in_by : 99;
}
static std::string plain(const std::string& s) { std::string r; for (size_t i = 0; i < s.size(); i++) if (!s.compare(i, 3, "　")) i += 2; else if (s[i] != ' ' && s[i] != '\n') r += s[i]; return r; }
static size_t end_of(const std::string& s, size_t i) {  // of a sentence or a line that is whole; npos: it is not yet
    for (; i < s.size(); i++) { if (s[i] == '\n') return i + 1; for (const char* x : {"。", "！", "？"}) if (!s.compare(i, 3, x)) return i + 3; if (std::strchr(".!?", s[i]) && i + 1 < s.size() && s[i + 1] == ' ' && !(i && std::isdigit((unsigned char)s[i - 1]))) return i + 2; }
    return s.npos;
}
std::string NotToEat::pass(const std::string& s, bool all) {
    rest_ += s; std::string out;
    while (!rest_.empty()) {
        size_t e = end_of(rest_, 0); if (e == rest_.npos) { if (!all) break; e = rest_.size(); }
        const std::string u = rest_.substr(0, e); rest_.erase(0, e); const bool begins = std::exchange(fresh_, u.ends_with('\n')), blank = u.find_first_not_of(" \t\n") == u.npos; if (blank && begins && empty_) continue; const bool after_gap = std::exchange(empty_, blank && begins); const auto as_before = [&] { if (begins) fresh_ = true, empty_ = after_gap; };  // a line of which nothing is left leaves no empty one
        bool mine = false; if (const std::string x = plain(u); !x.empty() && plain(said_first_).find(x) != std::string::npos) { mine = true; if (told_++ > 1) { as_before(); continue; } }  // the model says once more what the program said first
        const size_t high = begins ? rank(u) : 99;
        if (skipping_) {  // the rest of that line, and what is set in below it
            if (blank && begins) { gap_ = true; continue; } if (!begins || !(high <= depth_ || (high == 99 && gap_))) continue;
            skipping_ = false; if (gap_) out += '\n';
        }
        // Under 「避けたほうがよいもの：」 the points are a warning, up to the next heading or text.
        if (static const std::regex shun("避け|食べられ(な|ま)|食べてはいけ|食べない|控え|NG|ダメ|だめ|不可|avoid|not (to )?eat|do not", std::regex::icase); begins && !blank) { std::string s = u; while (!s.empty() && std::strchr(" \n*", s.back())) s.pop_back(); const bool head = high < 2 || s.ends_with("：") || s.ends_with(":"); if (head) to_avoid_ = std::regex_search(s, shun) && !(high < 99 && !offers(u).empty()); else if (high == 99) to_avoid_ = false; }
        if (!blank && !only_tell_ && !to_avoid_ && !offers(u).empty()) { left_out_ = true; if (high < 99) skipping_ = true, gap_ = false, depth_ = high; else if (!begins && fresh_) out += '\n'; else as_before(); continue; }
        if (!blank && !only_tell_ && !to_avoid_) usual_in(u); if (!blank && !std::exchange(mine, false)) told_of_ += u.size(); out += u;
    }
    return out;
}
std::string NotToEat::closing(bool japanese) const {
    if (only_tell_) return ""; std::string r = "\n\n", l; std::vector<std::string> of; for (auto& f : foods_) l += (l.empty() ? "" : japanese ? "、" : ", ") + f.name;
    if (left_out_) r += japanese ? "（" + l + "を使う料理の案は、答えから除きました。）\n" : "(Dishes with " + l + " were left out of this answer.)\n";
    if (told_of_ < 240 && std::all_of(foods_.begin(), foods_.end(), [](auto& f) { return f.known; }))  // little is left: what has none of the eight
        r += japanese ? "たとえば、塩のおにぎり、魚や鶏の塩焼き、ふかしたさつまいもなら、材料に" + l + "は入りません。\n" : "Rice with salt, fish or chicken grilled with salt, or a baked sweet potato have no " + l + " in them.\n";
    for (auto& u : usual_) if (std::find(of.begin(), of.end(), u.second) == of.end()) of.push_back(u.second);
    for (auto& f : of) { std::string d; for (auto& u : usual_) if (u.second == f) d += japanese ? "「" + u.first + "」" : (d.empty() ? "" : ", ") + u.first; r += japanese ? d + "には、ふつう" + f + "が入っています。入っていないと確かめられないものは食べないでください。\n" : d + " usually has " + f + ": do not eat it unless you know that it has none.\n"; }
    return r + (japanese ? "入っているかどうかは、商品の表示か店でしか確かめられません。" : "Only the label or the shop can tell for certain.");
}
}
