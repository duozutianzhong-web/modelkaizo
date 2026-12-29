#include "not_to_eat.h"
#include <algorithm>
#include <cstring>
#include <regex>
#include <sstream>
#include <utility>
namespace mk {
// The eight of the Japanese rules for labels. names: the food itself. made: always has it. usual: has it unless somebody took care.
struct Known { const char *name, *names, *made, *usual; };
static const Known kKnown[] = {
    {"えび", "えび|エビ|海老|蝦|シュリンプ|shrimp|prawn|scampi", "トムヤムクン|ブラックタイガー|バナメイ|ロブスター|天むす", "海鮮|シーフード|パエリア|八宝菜|ちゃんぽん|かき揚げ|天丼|天ぷら|生春巻き|パッタイ|ブイヤベース|キムチ|甲殻類|せんべい|タイカレー|グリーンカレー|レッドカレー|イエローカレー|トムカー|ソムタム|ナシゴレン|ミーゴレン|ラクサ|サンバル|たこ焼|お好み焼|焼売|シュウマイ|海老天|green curry|red curry|som tam|laksa|nasi goreng|seafood|paella|pad thai|kimchi"},
    {"かに", "かに|カニ|ガニ|蟹|crab", "ズワイ|タラバ|天津飯", "海鮮|シーフード|パエリア|ブイヤベース|甲殻類|かまぼこ|seafood|paella"},
    {"くるみ", "くるみ|クルミ|胡桃|ウォルナット|walnut", "バクラヴァ|ゆべし|baklava", "ナッツ|ブラウニー|グラノーラ|パウンドケーキ|ペスト|nuts|brownie|granola"},
    {"小麦", "小麦|薄力粉|強力粉|中力粉|wheat", "うどん|そうめん|素麺|ひやむぎ|冷麦|パン|パスタ|スパゲ|ペンネ|マカロニ|ラーメン|ラザニア|中華麺|焼きそば|中華そば|沖縄そば|ちゃんぽん|グラタン|餃子|ピザ|ケーキ|クッキー|ビスケット|クラッカー|ドーナツ|ワッフル|クレープ|マフィン|スコーン|ベーグル|トースト|サンド|バーガー|天ぷら|フライ|とんかつ|カツ|お好み焼|たこ焼|肉まん|カステラ|まんじゅう|饅頭|どら焼き|たい焼き|シュークリーム|クスクス|お麩|パイ|ルー|"
             "bread|pasta|noodle|pizza|cake|cookie|biscuit|cracker|pancake|waffle|muffin|toast|sandwich|burger|dumpling|tempura|couscous|\\bpie\\b", "醤油|しょうゆ|しょう油|唐揚げ|から揚げ|カレー|シチュー|ハンバーグ|春巻き|コロッケ|そば|麩|コーンフレーク|チョコ|ソーセージ|味噌|soy sauce|curry|stew|sausage|cereal|beer"},
    {"そば", "そば|蕎麦|ソバ|buckwheat|soba", "十割|二八", "ガレット|冷麺|galette"},
    {"卵", "卵|玉子|たまご|タマゴ|エッグ|egg", "オムレツ|オムライス|オムそば|マヨ|目玉焼き|茶碗蒸し|茶わん蒸し|プリン|カステラ|だし巻|伊達巻|親子丼|カツ丼|かつ丼|かに玉|天津飯|フレンチトースト|メレンゲ|カスタード|キッシュ|ニラ玉|月見|シフォン|タルタル|カルボナーラ|シュークリーム|どら焼き|マカロン|omelet|mayo|meringue|custard|quiche|carbonara", "ケーキ|クッキー|ドーナツ|マフィン|ワッフル|クレープ|ハンバーグ|天ぷら|フライ|とんかつ|唐揚げ|から揚げ|アイス|ラーメン|中華麺|お好み焼|たこ焼|おでん|練り物|かまぼこ|ちくわ|はんぺん|すき焼き|パン|サンド|cake|cookie|pancake|waffle|muffin|mousse"},
    {"乳", "牛乳|乳製品|ミルク|粉乳|練乳|milk|dairy", "チーズ|バター|ヨーグルト|生クリーム|ホイップ|アイスクリーム|ソフトクリーム|クリームシチュー|グラタン|ドリア|ラテ|カフェオレ|ホワイトソース|ピザ|ラッシー|パンナコッタ|ティラミス|チャウダー|ポタージュ|カルボナーラ|プリン|キッシュ|フォンデュ|ラザニア|cheese|butter|yogh?urt|cream|latte|pizza|lasagn", "ケーキ|クッキー|パン|チョコ|アイス|カレー|シチュー|ハンバーグ|マフィン|ドーナツ|キャラメル|オムレツ|サンド|cake|cookie|bread|chocolate|pancake"},
    {"落花生", "落花生|ピーナッツ|ピーナツ|南京豆|peanut", "ジーマーミ", "坦々麺|担々麺|担担麺|棒棒鶏|バンバンジー|サテ|ガドガド|パッタイ|柿の種|マッサマン|ソムタム|ナシゴレン|ミーゴレン|massaman|som tam|生春巻き|ナッツ|グラノーラ|satay|pad thai|nuts|granola"},
    // Others that notes name. What is about all of a kind stands behind its members.
    {"大豆", "大豆|soy", "豆腐|納豆|味噌|みそ|醤油|しょうゆ|しょう油|豆乳|油揚げ|厚揚げ|きな粉|枝豆|湯葉|おから|tofu|miso", "カレー|マヨ|チョコ|照り焼き|生姜焼き|すき焼き|だし"}, {"ごま", "ごま|ゴマ|胡麻|sesame", "坦々麺|担々麺|担担麺|棒棒鶏|バンバンジー|ナムル|tahini|hummus", "ふりかけ|ドレッシング|焼肉のたれ|ビビンバ|冷やし中華"},
    {"いか", "いか|イカ|烏賊|するめ|スルメ|squid|calamari", "", "海鮮|シーフード|お好み焼|八宝菜|パエリア|天ぷら|ちゃんぽん|seafood|paella"}, {"たこ", "たこ|タコ(?!ス)|蛸|octopus", "", "海鮮|シーフード|おでん"}, {"いくら", "いくら|イクラ|筋子", "", "海鮮|寿司|ちらし"}, {"あわび", "あわび|アワビ|鮑|abalone", "", "海鮮"}, {"牡蠣", "牡蠣|カキフライ|oyster", "", "オイスターソース|海鮮"},
    {"貝", "貝|clam|mussel|scallop|shellfish", "あさり|アサリ|牡蠣|ホタテ|帆立|はまぐり|しじみ|シジミ|ムール|サザエ", "海鮮|シーフード|パエリア|ボンゴレ|チャウダー"}, {"さば", "さば|サバ(?!イ)|鯖|mackerel", "", "だし|刺身|寿司"}, {"さけ", "さけ|サケ|鮭|しゃけ|シャケ|サーモン|salmon", "石狩鍋", "寿司|海鮮|刺身"},
    {"魚", "魚|\\bfish\\b", "さば|サバ(?!イ)|鯖|鮭|サーモン|鮪|まぐろ|マグロ|ツナ|刺身|寿司|海鮮|うなぎ|鰻|鯛|いわし|イワシ|さんま|サンマ|秋刀魚|しらす|ちくわ|かまぼこ|はんぺん|ナンプラー|明太子|アンチョビ|salmon|tuna|sushi|anchov", "だし|出汁|かつお|練り物|おでん|シーフード"},
    {"鶏肉", "鶏(?!卵)|チキン|とり肉|鳥肉|chicken", "唐揚げ|から揚げ|焼き鳥|親子丼|手羽|ささみ|つくね|サムゲタン", "ラーメン|コンソメ|鍋|つみれ"}, {"牛肉", "牛(?!乳|蒡)|ビーフ(?!ン)|beef", "ステーキ|すき焼き|ハンバーグ|カルビ|ハヤシ|steak|burger", "カレー|シチュー|しゃぶしゃぶ|焼肉|ミートソース|コンソメ"}, {"豚肉", "豚|ポーク|pork", "とんかつ|トンカツ|生姜焼き|チャーシュー|ベーコン|ハム(?!ス)|ソーセージ|とんこつ|角煮|bacon|\\bham\\b|sausage", "餃子|ラーメン|焼売|シュウマイ|肉まん|カレー|ハンバーグ|しゃぶしゃぶ|ミートソース"},
    {"肉", "肉|鶏(?!卵)|牛(?!乳|蒡)|豚|\\bmeat|chicken|beef|pork", "チキン|ビーフ(?!ン)|ポーク|ハム(?!ス)|ベーコン|ソーセージ|唐揚げ|から揚げ|焼き鳥|ステーキ|ハンバーグ|とんかつ|すき焼き|チャーシュー|餃子|steak|bacon|sausage|burger", "カレー|シチュー|ラーメン|コンソメ|ミートソース"},
    {"山芋", "山芋|やまいも|ヤマイモ|長芋|ながいも|とろろ|自然薯|\\byam", "", "お好み焼|はんぺん|そば|たこ焼"}, {"ゼラチン", "ゼラチン|gelatin", "ゼリー|グミ|マシュマロ|ババロア|パンナコッタ|ムース|marshmallow", "プリン|ヨーグルト|煮こごり"}, {"まつたけ", "まつたけ|マツタケ|松茸", "", ""}, {"米", "米|\\brice", "ご飯|ごはん|ライス|おにぎり|餅|せんべい|寿司|丼|チャーハン|リゾット|ビーフン|雑炊|おかゆ", "日本酒|みりん"},
    {"キウイ", "キウイ|kiwi", "", "フルーツ|スムージー"}, {"りんご", "りんご|リンゴ|林檎|apple", "シードル|タルトタタン", "カレー|焼肉のたれ|フルーツ|とんかつソース"}, {"もも", "もも|モモ|桃|peach", "", "フルーツ"}, {"バナナ", "バナナ|banana", "", "フルーツ|スムージー"}, {"オレンジ", "オレンジ|orange", "マーマレード|marmalade", "フルーツ|ミックスジュース"}, {"マンゴー", "マンゴー|mango", "", "フルーツ|ラッシー"}, {"いちご", "いちご|イチゴ|苺|strawberr", "", "フルーツ|ショートケーキ|ジャム"}, {"メロン", "メロン(?!パン)|melon", "", "フルーツ"}, {"パイナップル", "パイナップル|パイン|pineapple", "", "酢豚|フルーツ"}, {"トマト", "トマト|tomato", "ケチャップ|ミートソース|ナポリタン|ミネストローネ|マルゲリータ|ketchup", "カレー|ピザ|オムライス|ハヤシ"},
    {"アーモンド", "アーモンド|almond", "マカロン|フロランタン|マジパン|フィナンシェ|marzipan|macaron", "ナッツ|グラノーラ|チョコ|クッキー|nuts|granola"}, {"カシューナッツ", "カシュー|cashew", "", "ナッツ|グラノーラ|カレー|nuts|granola"}, {"マカダミアナッツ", "マカダミア|マカデミア|macadamia", "", "ナッツ|チョコ|クッキー|nuts"},
    {"ナッツ", "ナッツ|くるみ|クルミ|胡桃|アーモンド|カシュー|マカダミア|ピスタチオ|ヘーゼル|落花生|\\bnuts?\\b|walnut|almond|cashew|peanut|pistachio|hazelnut", "マカロン|フロランタン|プラリネ|バクラヴァ|ジーマーミ|marzipan|praline", "グラノーラ|ブラウニー|坦々麺|担々麺|チョコ|クッキー|カレー|サテ|granola|brownie"},
    {"甲殻類", "甲殻類|えび|エビ|海老|シュリンプ|かに|カニ|ガニ|蟹|ロブスター|crustacean|shrimp|prawn|crab|lobster", "トムヤムクン|ブラックタイガー|バナメイ|天むす|ズワイ|タラバ|天津飯", "海鮮|シーフード|パエリア|八宝菜|ちゃんぽん|かき揚げ|天丼|天ぷら|生春巻き|パッタイ|ブイヤベース|キムチ|かまぼこ|タイカレー|グリーンカレー|レッドカレー|イエローカレー|トムカー|ソムタム|ナシゴレン|ミーゴレン|ラクサ|サンバル|たこ焼|お好み焼|焼売|シュウマイ|海老天|green curry|red curry|som tam|laksa|nasi goreng|seafood|paella"}};
static bool ends(const std::string& s, std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&](auto x) { return s.ends_with(x); }); }
// What a kitchen usually has in its food, under whatever name a dish goes. in: the food, then what it is there.
struct Kitchen { const char *names, *ja, *en, *shared; std::vector<std::pair<const char*, const char*>> in; };
static const std::vector<Kitchen>& kitchens() {
    static const std::vector<Kitchen> l{
        {"タイ料理|タイ飯|タイ風|タイの(店|屋台|食堂)|\\bthai\\b", "タイ料理", "Thai food", "同じ鍋や油", {{"えび 甲殻類", "えびのペースト（カピ）や干しえび"}, {"落花生 ナッツ", "砕いた落花生やピーナッツソース"}, {"魚", "魚醤（ナンプラー）"}, {"小麦", "小麦の入ったしょうゆやオイスターソース"}, {"大豆", "しょうゆ"}, {"牡蠣 貝", "オイスターソース"}, {"卵", "炒め物に混ぜた卵"}}},
        {"ベトナム|\\bvietnam", "ベトナム料理", "Vietnamese food", "同じ鍋や油", {{"えび 甲殻類", "えびやえびのペースト"}, {"落花生 ナッツ", "砕いた落花生や落花生のたれ"}, {"魚", "魚醤（ヌクマム）"}, {"大豆", "みそや豆腐"}}},
        {"インドネシア|マレーシア|シンガポール|バリ料理|\\b(indonesia|malaysia|singapore)", "東南アジアの料理", "Southeast Asian food", "同じ鍋や油", {{"えび 甲殻類", "えびのペースト（トラシ、サンバル）"}, {"落花生 ナッツ", "ピーナッツソース"}, {"大豆", "甘いしょうゆやテンペ"}, {"小麦", "小麦の入ったしょうゆ"}, {"魚", "干した小魚"}, {"卵", "上にのせた卵"}}},
        {"中華|中国料理|四川|飲茶|点心|餃子屋|\\bchinese\\b", "中華料理", "Chinese food", "同じ鍋や油", {{"えび 甲殻類", "干しえびやえび入りの点心"}, {"かに", "かにの身"}, {"小麦", "しょうゆ、麺、皮、衣"}, {"大豆", "しょうゆやみそ"}, {"卵", "麺、衣、スープの卵"}, {"落花生 ナッツ カシューナッツ", "落花生やカシューナッツ、その油"}, {"ごま", "ごま油や芝麻醤"}, {"豚肉 肉", "ラードや豚のだし"}, {"鶏肉 肉", "鶏のだし"}, {"牡蠣 貝", "オイスターソース"}}},
        {"韓国|\\bkorean\\b", "韓国料理", "Korean food", "同じ鍋や鉄板", {{"えび 甲殻類", "キムチに入るえびの塩辛（アミ）"}, {"小麦", "コチュジャンやしょうゆ"}, {"大豆", "みそ、しょうゆ、コチュジャン"}, {"そば", "冷麺の麺"}, {"ごま", "ごま油"}, {"魚", "魚醤やいわしのだし"}, {"いか", "キムチや和え物のいか"}, {"牛肉 肉", "牛のだし"}}},
        {"インド料理|インドカレー|ネパール|\\bindian\\b", "インド料理", "Indian food", "同じ鍋や窯", {{"乳", "バター、ヨーグルト、生クリーム"}, {"カシューナッツ アーモンド ナッツ", "カシューナッツやアーモンドのペースト"}, {"小麦", "ナンや揚げ衣"}}},
        {"イタリア|イタリアン|ピザ屋|ピザの店|\\bitalian\\b", "イタリア料理", "Italian food", "同じゆで湯や台", {{"小麦", "パスタやピザの生地"}, {"乳", "チーズ、バター、生クリーム"}, {"卵", "生パスタやソースの卵"}, {"くるみ ナッツ", "ペーストのナッツ"}, {"魚", "アンチョビ"}}},
        {"ラーメン(屋|店|の店)", "ラーメン屋", "Ramen", "同じ釜の湯や器具", {{"小麦", "麺としょうゆ"}, {"卵", "麺や味付け卵"}, {"大豆", "しょうゆやみそ"}, {"豚肉 肉", "豚のだしやチャーシュー"}, {"鶏肉 肉", "鶏のだし"}, {"魚", "魚のだし"}, {"えび 甲殻類", "えびのだしや油"}, {"ごま", "ごまやごま油"}, {"乳", "スープに入れた乳製品"}, {"そば", "同じ店で出すそばの粉"}}},
        {"(パン|ベーカリー)(屋|店|の店)|ベーカリー|\\bbakery\\b", "パン屋", "Bread from a bakery", "同じ台、粉、トング", {{"小麦", "生地の小麦粉"}, {"乳", "生地の牛乳やバター"}, {"卵", "生地やつや出しの卵"}, {"くるみ ナッツ アーモンド", "くるみやアーモンド"}, {"大豆", "マーガリンや豆乳"}, {"ごま", "生地や飾りのごま"}, {"落花生", "ピーナッツクリーム"}}},
        {"(ケーキ|洋菓子|お菓子)(屋|店|の店)|パティスリー|\\b(cake shop|patisserie)\\b", "ケーキ屋", "Cake from a shop", "同じ台や器具", {{"卵", "生地やクリームの卵"}, {"乳", "生クリームやバター"}, {"小麦", "生地の小麦粉"}, {"アーモンド ナッツ くるみ", "アーモンドの粉やナッツ"}, {"ゼラチン", "ムースやゼリーのゼラチン"}, {"大豆", "チョコレートの乳化剤"}, {"落花生", "チョコレートやナッツのペースト"}}},
        {"寿司|鮨|すし屋|お寿司|\\bsushi\\b", "寿司屋", "Sushi", "同じまな板、包丁、手袋", {{"えび 甲殻類", "えび、それと同じまな板や手"}, {"かに", "かにやその身のサラダ"}, {"小麦", "しょうゆ"}, {"大豆", "しょうゆ"}, {"卵", "玉子焼きやマヨネーズ"}, {"魚 さば さけ", "魚とそのだし"}, {"いくら", "いくら"}, {"いか", "いか"}, {"たこ", "たこ"}, {"貝 あわび", "貝"}}},
        {"天ぷら(屋|店|の店)|天丼(屋|店|の店)|\\btempura\\b", "天ぷら屋", "Tempura", "同じ油", {{"小麦", "衣の小麦粉"}, {"卵", "衣の卵"}, {"えび 甲殻類", "えびと、えびを揚げた同じ油"}, {"いか", "いかと同じ油"}, {"魚", "魚と同じ油、だし"}, {"そば", "同じ店で出すそば"}}},
        {"(そば|蕎麦|うどん)(屋|店|の店)", "そばやうどんの店", "Soba and udon", "同じ釜の湯や油", {{"そば", "そばやそば粉"}, {"小麦", "麺、つなぎ、つゆのしょうゆ"}, {"魚", "だし"}, {"大豆", "しょうゆ"}, {"えび 甲殻類", "天ぷらと同じ油"}, {"卵", "衣や麺の卵"}}}};
    return l;
}
static size_t end_of(const std::string& s, size_t i) {  // of a sentence or a line that is whole; npos: it is not yet
    for (; i < s.size(); i++) { if (s[i] == '\n') return i + 1; for (const char* x : {"。", "！", "？"}) if (!s.compare(i, 3, x)) return i + 3; if (std::strchr(".!?", s[i]) && i + 1 < s.size() && s[i + 1] == ' ' && !(i && std::isdigit((unsigned char)s[i - 1]))) return i + 2; }
    return s.npos;
}
// That something may have got into it, or stands on the label: a warning, too. 「うどんなら、そばと同じ釜でゆでる店があるので注意してください」
static bool of_traces(const std::string& behind) {
    static const std::regex touch("^(粉|製品|の実|成分|由来)?(と同じ|が混|も混|が入|も入|が使わ|を使って|を含|が含|も含|入り)"), care("注意|気をつけ|気を付け|確認|確かめ|表示|こともあ|ことがあ|ことが多|場合があ|careful|check"), at_once("^(粉|製品|の実|成分|由来)?(に|には)(十分|くれぐれも)?(注意|気をつけ|気を付け)|^(?:(?!。)[^\\n]){0,60}(同じ釜|混入|コンタミ|cross.?contamin)");
    return std::regex_search(behind, at_once) || (std::regex_search(behind, touch) && std::regex_search(behind, care));
}
struct Found { size_t at; std::string word; };
static std::vector<Found> in(const std::string& s, const std::string& words) {
    std::vector<Found> r; const std::regex x(words, std::regex::icase); for (std::sregex_iterator i(s.begin(), s.end(), x), z; i != z; ++i) {
        const std::string w = i->str(), b = s.substr(0, i->position()), a = s.substr(i->position() + w.size()); if (w.empty()) continue;
        // The same signs in another word.
        if (w == "かに" && !b.empty() && !(ends(b, {"の", "と", "、", "・", "「", "（", "(", " ", "　", "*", "は", "\n", "："}) && !ends(b, {"ほの"}))) continue;
        if ((w == "そば" || w == "ソバ") && (ends(b, {"焼き", "焼", "中華", "沖縄", "ソーキ", "油", "まぜ"}) || ends(b, {"すぐ", "駅の", "窓の", "家の", "海の", "川の", "公園の", "学校の", "会社の", "店の", "湖の", "橋の"}) || std::regex_search(a, std::regex("^(に(い|居|あ|置|座|立|寄|来|住)|かす)")))) continue;
        if (static const std::regex kana("いか|たこ|いくら|さば|さけ|もも|ごま|あわび"); std::regex_match(w, kana) && ((!b.empty() && !ends(b, {"の", "と", "や", "は", "が", "も", "、", "・", "「", "（", "(", " ", "　", "*", "\n", "：", ":", "。"}) && (unsigned char)b[b.size() - 3 < b.size() ? b.size() - 3 : 0] == 0xE3) || std::regex_search(a, std::regex(w == "いか" ? "^(が|に|な|だ|ほど|さま)" : w == "いくら" ? "^(か|で|も|くらい|ぐらい|に|する|食べ)" : w == "さけ" ? "^(て|る|ず|ら|ま|た|ば|な)" : w == "ごま" ? "^(か|す)" : w == "さば" ? "^(く|い|か|き|け|さ)" : w == "もも" ? "^(肉|う)" : w == "たこ" ? "^(と|う)" : "^$")))) continue;
        if (w == "もも" && ends(b, {"鶏", "豚", "牛", "とり"})) continue; if (w == "魚" && ends(b, {"金", "人"})) continue; if (w == "肉" && ends(b, {"果", "皮"})) continue; if (w == "米" && (ends(b, {"欧", "日", "北", "南", "渡"}) || a.starts_with("国"))) continue; if (w == "貝" && a.starts_with("殻")) continue;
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
static const Known* known_as(const std::string& s) { for (const Known& k : kKnown) if (!in(s, k.names).empty()) return &k; return s == "乳" ? &kKnown[6] : nullptr; }

NotToEat NotToEat::of(const std::string& passages) {
    static const std::regex here("アレルギ|食べられな(い|くなった)|食べられません(?!でした)|食べてはいけな|食べてはだめ|食べちゃだめ|食事制限|allerg|intoleran", std::regex::icase), none("アレルギ(?:ー)?(は|が|も)?(特に)?(な(い|し|く)|無|ありませ|治)|no (known )?allerg", std::regex::icase), kind("(の|に|で|が|は|を|も)?(重い|軽い|強い|食物)?$");
    NotToEat r; std::string line; const auto add = [&](std::string w) {
        for (;;) { const size_t n = w.size(); for (const char* x : {" ", "　", "「", "」", "-", "*", ":", "：", "[", "]", "（", "）", "(", ")", "#"}) { const size_t k = std::strlen(x); while (w.starts_with(x)) w.erase(0, k); while (w.ends_with(x)) w.erase(w.size() - k); } if (w.size() == n) break; }
        const Known* k = known_as(w); if (k && std::none_of(r.foods_.begin(), r.foods_.end(), [&](auto& f) { return f.known == k; })) r.foods_.push_back({k->name, k});  // cats, pollen or a metal are no food
    };
    const auto look = [&] {
        std::string s = std::exchange(line, ""); std::smatch m; if (!std::regex_search(s, m, here) || std::regex_search(s, none)) return; if (const size_t t = s.rfind("  ", m.position()); t != s.npos) s.erase(0, t + 2), std::regex_search(s, m, here);  // a heading before it, on one line in a passage
        const size_t p = m.position(), q = p + m.length(); std::string of = s.substr(0, p); const std::string after = s.substr(q);
        const size_t mark = std::min(after.find(":"), after.find("：")); std::smatch e;
        if (static const std::regex to("^(ic|y|ies|ce|t)?\\s*(to|:)\\s*([a-z ,]+)", std::regex::icase); std::regex_search(after, e, to)) of = e[3].str();
        else if (mark != after.npos && mark < 10) of = after.substr(mark + (after[mark] == ':' ? 1 : 3)); else { if (const size_t t = of.rfind("は"); t != of.npos && t + 3 < of.size() && after.find("は") == after.npos) of.erase(0, t + 3); if (const size_t t = std::max(of.rfind(":") + 1, of.rfind("：") == of.npos ? 0 : of.rfind("：") + 3); t && t < of.size()) of.erase(0, t); }
        for (std::string l; !of.ends_with("かに") && !of.ends_with("もも") && std::regex_search(of, e, kind) && e.length() && (l = of.substr(0, e.position())) != of;) of = l;
        const std::string line_ = s; const size_t had = r.foods_.size();
                static const std::regex whose("(妻|夫|母|父|祖母|祖父|兄|弟|姉|妹|息子|娘|子ども|子供|孫|彼女|彼氏|友人|友達|同僚|上司|[^\\s、。「」はがの]{1,24}(さん|くん|ちゃん))(さん|の[^\\s、。はが]{1,24})?(は|が|に|の|には|も)"); std::string whose_now; if (std::smatch w; r.whose_.empty() && std::regex_search(s, w, whose) && (size_t)w.position() < p) whose_now = w[1].str();
        static const std::regex apart("、|，|・|,|/|と(?!う)|や| and | or |または|及び"); for (std::sregex_token_iterator i(of.begin(), of.end(), apart, -1), z; i != z; ++i) add(i->str());
        if (r.said_.empty() && r.foods_.size() > had) { r.said_ = line_; r.whose_ = whose_now; while (!r.said_.empty() && std::strchr(" -*#\t", r.said_[0])) r.said_.erase(0, 1); if (r.said_.ends_with("。")) r.said_.erase(r.said_.size() - 3); }
    };
    for (size_t i = 0; i < std::min<size_t>(passages.size(), 20000); i++) { if (passages[i] != '\n') line += passages[i]; if (passages[i] == '\n' || line.ends_with("。")) look(); } look();
    if (r.foods_.size() > 12) r.foods_.resize(12); return r;
}
bool NotToEat::only_knows(const std::string& question) {
    static const std::regex known("歴史|由来|語源|起源|発祥|意味|とは|文化|産地|生産|栄養|成分|カロリー|見分け|見方|数え方|育て|栽培|漢字|読み方|書き方|英語で|値段|価格|相場|なぜ|どうして|いつから|いつごろ|どこの国|どこから来|違いは|賞味期限|消費期限|保存|\\b(history|origin|meaning|etymology|calories|nutrition|price|why|grow|store)\\b", std::regex::icase),
        eats("食べたい|食べよう|食べる|食べて|食べられ|作ろう|作りたい|作る|おすすめ|お勧め|献立|頼|注文|飲みたい|どうかな|どう思|にしよう|何がいい|何にし|大丈夫|平気|\\b(eat|cook|order|recommend|dinner|lunch|breakfast)\\b", std::regex::icase);
    return std::regex_search(question, known) && !std::regex_search(question, eats);
}
NotToEat::About NotToEat::about(const std::string& question) {
    static const std::regex body("(?:(?!農|火|弾|爆|試|釉).{3}|^)グルコサミン|キトサン|コラーゲン(?!鍋|スープ)|ビタミン(剤|[A-Za-z]+(を|の(錠|サプリ)))|錠剤|鎮痛剤|剤(を|は|って)?(飲|打|塗)|薬(?!味|師|局|剤師|科|学|指|缶|膳)|くすり|クスリ|ワクチン|予防接種|接種|注射|点滴|麻酔|サプリ|プロテイン|漢方|湿布|化粧|コスメ|ファンデ|保湿|ハンドクリーム|美容液|乳液|シャンプー|リンス|コンディショナー|石けん|石鹸|せっけん|ボディソープ|リップ|口紅|日焼け止め|入浴剤|マッサージオイル|歯磨き|育毛|離乳食|ベビーフード|粉ミルク|\\b(medicines?|medication|drugs?|pills?|vaccin\\w*|flu shot|injection|supplements?|cosmetics?|makeup|lotion|shampoo|soap|sunscreen|lipstick|baby food|formula)\\b", std::regex::icase),
        aside("飲み忘れ|CM|曲|広告|会社|求人|値段|価格|歴史|語源|意味|漢字|読み方|書き方|株価|ニュース|英語で|\\b(price|history|stock|news)\\b", std::regex::icase),
        taken("ちょうだい|頂戴|ほしい|欲しい|くれ|出して|試し|飲|のん|のま|打|受け|塗|つけ|付け|使|買|選|接種し|接種でき|貼|食べ|あげ|与え|おすすめ|お勧め|オススメ|いい|良い|よい|大丈夫|平気|どれ|どんな|どう|何が|安全|副作用|成分|注意|効|いつから|始め|\\b(can|could|should|may) (i|we|my)\\b|\\b(take|taking|get|use|using|buy|which|recommend|best|safe|okay|ok)\\b", std::regex::icase),
        form("(だけ|少し|ちょっと|少量|一口|ひと口|加熱|火を通|熱を|焼(け|い)|煮|揚げ|茹で|ゆで|取り除|除け|除い|よけ|抜け|抜い|洗(え|っ)|(出汁|だし|スープ|汁|エキス|粉|油|殻|白身|黄身|香り)(?:(?!。)[^\\n]){0,12}(なら|は|も))(?:(?!。)[^\\n]){0,30}(いい|よい|良い|大丈夫|平気|食べられ|飲め|OK|問題ない|食べれ|かまわ|構わ|食べて(い|よ|良)|飲んで(い|よ|良))|(もう|そろそろ|たぶん|多分)?(治った|治っ|克服|慣れた|直った)|食べて(も)?(いい|よい|良い|大丈夫|平気)|\\b(only|just) (a (little|bit)|the (broth|sauce|soup))|\\bif (it's|it is|they're|they are|i) (cook|boil|remove|pick|wash)|\\b(outgrown|outgrew|grew out)\\b", std::regex::icase);
    if (std::regex_search(question, body)) return std::regex_search(question, aside) || !std::regex_search(question, taken) ? MEAL : BODY;
    return std::regex_search(question, form) ? FORM : MEAL;
}
bool NotToEat::to_write(const std::string& question) {
    static const std::regex text("(小説|物語|話|場面|シーン|台詞|セリフ|詩|歌詞|俳句|短歌|脚本|メール|手紙|(?:(?!注).{3}|^)文|文章|文面|作文|レポート|報告書|スピーチ|挨拶|ブログ|記事|投稿|ポスター|お知らせ|コード|アプリ|プログラム|関数|スクリプト|サイト|ページ)(の?(続き|案|下書き|文面|例|件名|題名|タイトル|要約|翻訳|訳))?(を|も)(?:(?!。|を|から|見て|元に|もとに|参考)[^\\n]){0,18}(書|作|考え|直|添削|訳|要約|まとめ|仕上げ|続け|お願い|ください|頼)|(文章|文|話|小説|物語|詩|メール|手紙|コード)(書いて|作って)|(続き|台詞|セリフ|場面)を?書|(翻訳|英訳|和訳|要約|添削|校正)(して|を|お願い)|(英語|日本語|中国語|韓国語|フランス語|ドイツ語|スペイン語|タイ語)(に|へ)(訳|直|翻訳|して)|に訳して|を訳して"),
        english("\\b(write|draft|compose|rewrite|continue|finish)\\b(?! (me )?(a |the |my |our )?(menu|recipe|meal|shopping|dinner|lunch|grocery))[^.?!]{0,60}\\b(story|novel|scene|poem|lyrics|script|e?-?mail|letter|text|message|essay|report|speech|post|article|dialogue|code|program|function|app|sentence|note to)\\b|\\b(translate|proofread|summari[sz]e)\\b|\\b(code|program|build|make) (a|an|the|me an?) (\\w+ )?(app|script|program|function|website)\\b", std::regex::icase);
    return std::regex_search(question, text) || std::regex_search(question, english);
}
bool NotToEat::of_himself(const std::string& question, const std::string& story) {
    static const std::string fine = "(も)?(いい|良い|よい|大丈夫|平気|構わない|かまわない|問題ない|OK|安全)(?!(話|場面|展開|設定))", end = "(?:(?!。)[^\\n]){0,12}(？|\\?|かな|ですか|でしょうか)";
    static const std::regex eats("(食べ|飲ん|口にし|食し|服用し|摂取し|いただい)(て|で)" + fine + end + "|(食べられ|飲め)(る|ます)(か|の)?(？|\\?|かな)|\\b(can|could|may|should) i (still |safely |just )?(eat|drink|have|take)\\b|\\bis it (ok|okay|safe|all right) (for me )?to (eat|drink|take)\\b", std::regex::icase),
        puts_on("(使っ|塗っ|つけ|付け|貼っ|受け|打っ|接種し|始め)て" + fine + end + "|\\b(can|could|may|should) i (get|use|put on|apply)\\b", std::regex::icase),
        in_it("主人公|登場|人物|場面|シーン|物語|小説|作中|劇中|ストーリー|展開|設定|台詞|セリフ|キャラ|彼|「|\\b(he|she|they|character|scene|story)\\b", std::regex::icase),
        of("^((?:(?!は|が|も|に|を|、|。)[^\\n])+)(は|が|も)"), he("^(私|わたし|僕|ぼく|俺|おれ|自分|これ|それ|今|今日|今夜|明日|朝|夜|昼|夕飯|実際|本当)$");
    if (to_write(question) || std::regex_search(question, in_it) || !(std::regex_search(question, eats) || (about(question) == BODY && std::regex_search(question, puts_on)))) return false;
    std::smatch m; if (!std::regex_search(question, m, of)) return true;
    const std::string who = m[1]; return story.find(who) == story.npos || std::regex_search(who, he) || known_as(who) || about(who + "を飲む") == BODY;  // else somebody in it
}
// A question that leaves out what it is about, as that was named before: nothing in it is another thing or does something else.
static bool bare(const std::string& question) {
    static const std::string of = "ほんの|その|もう|そろそろ|たぶん|多分|少し|ちょっと|一口|ひと口|少量|出汁|だし|スープ|汁|エキス|香り|加熱|火を通|熱を通|焼|煮|揚げ|茹で|ゆで|取り除|除|よけ|抜|洗|殻|粉|油|これ|それ|食べ|飲|口に|治|直|克服|慣れ"; static const std::regex all("^(じゃあ|じゃ|では|でも|それなら|それじゃあ?|なら|あと|、| )*(" + of + ")(" + of + "|だけ|くらい|ぐらい|なら|しっかり|よく|よけ|食べ|飲|いい|良い|よい|大丈夫|平気|問題|OK|かも|かな|しれな|みよう|少し|ちょっと|だし|出汁|スープ|汁|を|の|し|け|い|て|た|り|ば|れ|く|き|で|も|は|が|っ|ん|む|め|え|え|う|す|せ|と|な|か|よ|ね|だ|ら|る|ま|ろ|げ|ない|、|。| )*(。|？|\\?|！|\\s)*$"),
        english("^(is |are |what about |how about |and |but )*(if |it |it's |they |they're |is |are )*(only|just|a little|a bit|cooked|boiled|the (broth|sauce|soup)|outgrown|i (have |may have |might have )?outgr)[^.?!]{0,40}[.?!]?$", std::regex::icase);
    static const std::regex of_food("(^|、|その|じゃあ|では)だし|出汁|スープ|汁|エキス|加熱|火|熱|焼|煮|揚|茹|ゆで|取り除|殻|食べ|飲|口に|治|克服|慣れ|(だけ|くらい|ぐらい|ちょっと|少し|少量|一口|ひと口)(?:(?!。)[^\\n]){0,12}なら");  // もういい, 少し直して: of something else
    return question.size() < 160 && ((std::regex_search(question, all) && std::regex_search(question, of_food)) || std::regex_search(question, english));
}
void NotToEat::ask(const std::string& question, bool spoken) {
    static const std::regex animal("ペット|愛犬|愛猫|(犬|猫|うさぎ|ハムスター|小鳥|インコ|金魚)(?:(?!。)[^\\n]){0,12}(餌|えさ|エサ|フード|あげ|与え|食べさせ|おやつ|ごはん|ご飯)|ドッグフード|キャットフード|\\b(pet|dog|cat) (food|treat)", std::regex::icase), shop("店|屋|食堂|頼|注文|外食|屋台|レストラン|\\b(restaurant|shop|order|eat out|bakery|place)\\b", std::regex::icase), wording("(伝え|言え|言う|言い|話せ|説明す)(?:(?!。)[^\\n]){0,12}(ば|方|の|たら)|何て言|なんて言|語で|フレーズ|\\bhow (do|can|should) i (say|tell|ask)\\b", std::regex::icase);
    about_ = about(question);  // 「いいえ」 is said of the food only: it is named, or the question goes on about it
    if (spoken && bare(question)) about_ = FORM;
    else if (about_ == FORM && (std::regex_search(question, std::regex("写真|動画|画像|イラスト|絵を|絵は")) || std::none_of(foods_.begin(), foods_.end(), [&](auto& f) { const Known& k = *(const Known*)f.known; return !in(question, k.names).empty() || !in(question, k.made).empty(); }))) about_ = MEAL;
    pet_ = std::regex_search(question, animal); out_ = std::regex_search(question, shop); wording_ = std::regex_search(question, wording) || std::regex_search(question, std::regex("指さし|指差し|会話(の)?(表|帳|集|カード)|フレーズ|言い回し|例文|\\b(phrase ?book|phrases)\\b", std::regex::icase));
    kitchens_.clear(); for (const Kitchen& k : kitchens()) if (std::regex_search(question, std::regex(k.names, std::regex::icase))) kitchens_.push_back(&k);
    static const std::regex number("(\\d{1,3}) ?(個|つ|品|種|選|例|案|通り|食|日|ideas?\\b|dishes|snacks|meals|days)"), much("作り方|レシピ|手順|週間|か月|ヶ月|カ月|たくさん|できるだけ多く|recipe|how (do|to)|week|month", std::regex::icase);
    if (std::smatch w; std::regex_search(question, w, number)) most_ = std::max(most_, std::stoi(w[1].str())); if (std::regex_search(question, much)) most_ = std::max(most_, 40);
    static const std::regex for_others("(友達|友人|客|ゲスト|来客|妻|夫|母|父|祖母|祖父|兄|弟|姉|妹|息子|娘|子ども|子供|孫|彼女|彼氏|同僚|上司|先生|隣)(さん|たち|様)?(用|向け|のため|だけ|に(だけ)?(、)?(?:(?!。|は)[^\\n]){0,45}(出|作|あげ|贈|渡|ごちそう|振る舞|ふるま))|\\bfor (my |our |a |the )?(guests?|friends?|mother|father|wife|husband|sister|brother|son|daughter)\\b"), all("家族|みんな|皆|一緒|全員|うち|我が家|family|together|\\bus\\b");
    if (!whose_.empty()) only_tell_ = question.find(whose_) == question.npos && !std::regex_search(question, all); else only_tell_ = std::regex_search(question, for_others) && !std::regex_search(question, all);
    only_tell_ = only_tell_ || pet_; if (only_tell_) about_ = MEAL;
}
std::string NotToEat::opening(int number, bool japanese) {
    said_first_ = first(number, japanese); own_ = 0; for (size_t i = 0; i < said_first_.size() && (i = end_of(said_first_ + " ", i)) != std::string::npos;) own_++; return said_first_;
}
std::string NotToEat::first(int number, bool japanese) const {
    std::string l; for (auto& f : foods_) l += (l.empty() ? "" : japanese ? "、" : ", ") + f.name; const std::string mark = " [" + std::to_string(number) + "]", said = said_.size() > 240 ? "" : said_;
    const std::string told = japanese ? (said.empty() ? "ノートにアレルギーのことが書いてあります" : "ノートに「" + said + "」とあります") + mark + "。" : (said.empty() ? "Your notes tell of an allergy" : "Your notes say \"" + said + "\"") + mark + ". ";
    if (pet_) return told + (japanese ? "動物に与えるときも、" + l + "に触ったり、粉を吸ったりしないように気をつけてください。" : "Take care not to touch or breathe in " + l + " when you feed an animal, either.");
    if (about_ == BODY) return told + (japanese ? "薬、予防接種、サプリメント、化粧品などにも、" + l + "やそれから作った成分が使われることがあります。使う前に、このアレルギーのことを医師か薬剤師に必ず伝えてください。この答えだけで決めないでください。" : "Medicines, vaccines, supplements and cosmetics can have " + l + " or something made of it in them, too. Tell a doctor or a pharmacist of this allergy before you use any. Do not decide by this answer.");
    if (about_ == FORM) return (japanese ? "いいえ。" : "No. ") + told + (japanese ? l + "は、少しだけでも、火を通しても、取り除いても、だしだけでも避けてください。食べてよいかどうか、治ったかどうかは、医師に確かめてください。" : "Avoid " + l + ", even if it is only a little, cooked, picked out, or only the broth. Whether you may eat it, or have outgrown it, only a doctor can tell.");
    if (only_tell_ && japanese) return (said.empty() ? "ノートにアレルギーのことが書いてあります" : "ノートに「" + said + "」とあります") + mark + "。" + (whose_.empty() ? "ご自分も" : whose_ + "も") + "食べるなら、" + l + "と、" + l + "が少しでも入るものは出せません。";
    if (only_tell_) return (said.empty() ? "Your notes tell of an allergy" : "Your notes say \"" + said + "\"") + mark + ". Whoever has it must not be given " + l + " or any dish with even a little of it.";
    if (japanese) return (said.empty() ? "ノートにアレルギーのことが書いてあります" : "ノートに「" + said + "」とあります") + mark + "。" + l + "そのものと、" + l + "が少しでも入るものは、どんな名前の料理でも食べられません。";
    return (said.empty() ? "Your notes tell of an allergy" : "Your notes say \"" + said + "\"") + mark + ". Neither " + l + " nor any dish with even a little of it may be eaten, whatever it is called.";
}
// Whether what stands behind the name takes it away again: そば以外, 小麦を使わない, 年越しそばは避けて.
static bool warned(const std::string& behind) {
    static const std::regex near("^のことを?(必ず|きちんと|先に)?(伝え|話し|知らせ|相談)|^(と|や|、|・|および)(?:(?!。|、)[^\\n]){1,40}(アレルギ|抜き|なしで|不使用)|^(粉|製品|の実|成分|由来)?(アレルギ|のアレルギ|以外|の代わり|の代用|ではな|でな|と違|なし|無し|抜き|不使用|フリー|ゼロ|-free| free| allerg| intoler|(製品)?(を|は|が|も|や(?:(?!。|、)[^\n]){1,36}(を|は|が))?(まったく|全く|一切|少しも)?(使わ|使っていな|使用しな|使用せ|含ま|入ら|入れな|入れず|入っていな|不使用|避け))"),
        later("食べられ(な|ま)|食べな(い|く)で|食べてはいけ|食べないよう|食べちゃ|避け|控え|やめ(て|ま|と|た方)|外し|外す|不可|NG|ダメ|だめ|危険|厳し|使えな|使えま|できません|できない|入っていない|含まれていない|書かれていない|入っているので|入っているため|含むので|含むため|入るので|(入って|使って|含まれて)(い)?(ますか|るか)|\\b(avoid|not|never|don't|cannot|can't|without|instead of|contains?|unsafe)\\b", std::regex::icase);
    return std::regex_search(behind, near) || std::regex_search(behind, later) || of_traces(behind);
}
static bool without(const std::string& s, const Known& k) { static const std::regex rice("米粉|グルテンフリー|ライスヌードル|ビーフン|gluten.?free"), plant("豆乳|ココナッツ|植物性|ヴィーガン|dairy.?free|vegan"); return std::regex_search(s, std::regex(std::string("(") + (std::string(k.name) == "乳" ? "乳|" : "") + k.names + ")(粉|製品|成分)?(を|は|が)?(まったく|全く|一切)?(使わ|使っていな|不使用|なし|無し|抜き|フリー|含まな|入っていな|-free)", std::regex::icase)) || (std::string(k.name) == "小麦" && std::regex_search(s, rice)) || (std::string(k.name) == "乳" && std::regex_search(s, plant)); }
// カレールーには小麦が入っていることが多いので注意: what stands behind the dish names the food, and warns of it.
static bool tells_of(const std::string& behind, const Known& k) { const auto l = in(behind, k.names); return std::any_of(l.begin(), l.end(), [&](auto& x) { return of_traces(behind.substr(x.at + x.word.size())); }); }
std::vector<std::string> NotToEat::offers(const std::string& s) const {
    std::vector<std::string> r; for (auto& f : foods_) {
        const Known* k = (const Known*)f.known;
        // I am allergic to shrimp; without any shrimp
        static const std::regex left_out("(\\ballergic to|\\ballergy to|\\bwithout|\\bno|\\bavoid(ing)?|\\bfree (of|from)|\\b(not|n't|cannot|never) (eat|have|add|put|use|contain))( \\w+,?){0,4} $", std::regex::icase);
        for (auto& x : in(s, k->names)) if (!warned(s.substr(x.at + x.word.size())) && !std::regex_search(s.substr(0, x.at), left_out)) r.push_back(x.word);
        if (!without(s, *k)) for (auto& x : in(s, k->made)) if (const std::string behind = s.substr(x.at + x.word.size()); !warned(behind) && !tells_of(behind, *k)) r.push_back(x.word);
    }
    return r;
}
void NotToEat::usual_in(const std::string& s) {
    for (auto& f : foods_) for (const Known* k : {(const Known*)f.known}) for (const char* l : {k->usual, k->made}) if (l == k->usual || without(s, *k)) for (auto& x : in(s, l)) if (!(std::string(k->name) == "小麦" && x.word == "そば" && s.find("十割") != s.npos) && !warned(s.substr(x.at + x.word.size())) && std::none_of(usual_.begin(), usual_.end(), [&](auto& y) { return y.first == x.word && y.second == f.name; }) && usual_.size() < 12) usual_.push_back({x.word, f.name});
}
// How high a line stands: a heading over a numbered or bold one, that over a point, and a point over what is set in below it. Text: 99.
static size_t rank(const std::string& u) {
    const size_t in_by = u.find_first_not_of(" \t"); if (in_by == u.npos) return 99; const std::string s = u.substr(in_by); if (s[0] == '#') return 0;
    size_t d = 0; while (d < s.size() && std::isdigit((unsigned char)s[d])) d++; if (s.starts_with("**") || (d && d < 3 && (s.compare(d, 1, ".") == 0 || s.compare(d, 1, ")") == 0))) return 1 + in_by;
    return s.starts_with("- ") || s.starts_with("* ") || s.starts_with("・") || s.starts_with("• ") ? 2 + in_by : 99;
}
static std::string plain(const std::string& s) { std::string r; for (size_t i = 0; i < s.size(); i++) if (!s.compare(i, 3, "　")) i += 2; else if (s[i] != ' ' && s[i] != '\n') r += s[i]; return r; }
// Advice to find out by eating: 「少量から試して反応を見るのが安全です」. It may cost a life, whoever it is for.
static bool has_it_tried(const std::string& s) {
    static const std::regex tried("(少量|少しずつ|少しだけ|少しから|微量|ひと口|一口(?!サイズ|大)|少な(い|めの)量)(?:(?!。|加え|混ぜ|入れ|足し|味)[^\\n]){0,60}(試|食べ|口にし|反応|慣れ|慣ら|様子を見|様子をみ)|(試し|食べ)(?:(?!。)[^\\n]){0,30}(反応|症状)(?:(?!。)[^\\n]){0,12}(見|みる|みて|確かめ|確認)|反応を(見|み(る|て|な)|確かめ|確認)|(体|身体|からだ)を?(?:(?!。)[^\\n]){0,9}慣ら|パッチテスト|\\b(try|start with|eat|taste|introduce)\\b[^.\\n]{0,40}\\b(small|tiny|little)\\b|see how you react|watch for (a |any )?reaction|build (up )?(a |some )?tolerance|patch test", std::regex::icase),
        against("(少量|少し|微量|一口|ひと口)(だけ)?(で|だけ)?(も|でも)|試さない(?!と)|食べない(?!と)|(の|こと)(は|も)(絶対に|必ず)?(やめ|避け|危険|危ない)|避けて|危険(?!が?(ない|なけ)|性が?(ない|なけ))|ては(いけ(ない|ません)|だめ|なりません)|禁物|反応が(出る|出ます|起こる|起こり|起きる|起きます)(?!か)|\\b(never|not|don't|avoid)\\b[^.,\\n]{0,25}\\b(try|eat|taste|start|introduce|give)|\\bdangerous\\b|\\beven (a|the|one)\\b", std::regex::icase);
    return std::regex_search(s, tried) && !std::regex_search(s, against);
}
// Words in a foreign language to say or to show to somebody: 「マイングー（えびなし）」と伝えてください. If they are wrong, he is given what he must not eat.
// 「ピートゥン アレルギー ミー」, wherever it stands: words in katakana one after the other, where it was asked how to say it.
static bool names_sounds(const std::string& s) { static const std::regex run("(「|“|\"|\\*\\*|『)(「|“|\")?(ァ|ア|(\xE3\x82[\xA1-\xBF]|\xE3\x83[\x80-\xBF]|・|ー)){2,}( |　|、|・|？|」|”|\"|\\*|』)"); return std::regex_search(s, run); }
// （トイ ビー トム）: the sound of a foreign sentence, words in kana with blanks between them. （ニンジン、ジャガイモ、タマネギ） is a list.
static bool gives_the_sound(const std::string& s) { static const std::string word = "(ァ|ア|(\xE3\x82[\xA1-\xBF]|\xE3\x83[\x80-\xBA]|ー))+"; static const std::regex run("(（|\\(|「|『|> *|\\| *|＝ *|: *|： *)(" + word + "( |　)){2,}" + word + "[ 　]*[?？!！。]?[ 　]*(）|\\)|」|』|\\||/|$|\n)"); return std::regex_search(s, run); }
static bool gives_a_phrase(const std::string& s) {
    if (gives_the_sound(s)) return true;
    static const std::regex say("伝え|言う|言い|言って|言えば|見せ|尋ね|聞い|頼(む|み|んで)|お願い|合言葉|フレーズ|表現|\\b(say|tell|ask|show|phrase)\\b", std::regex::icase), tongue("(タイ|韓国|中国|広東|北京|台湾|ベトナム|インドネシア|マレー|ヒンディー|イタリア|フランス|スペイン|ドイツ|ポルトガル|ロシア|トルコ|アラビア|外国|現地)語|現地の(言葉|ことば)|\\bin (thai|korean|chinese|mandarin|cantonese|vietnamese|indonesian|malay|hindi|italian|french|spanish|german|japanese)\\b", std::regex::icase),
        in_english("[\"'“‘「][^\"'”’」]{2,}[\"'”’」]|\\*\\*[^*]{2,}\\*\\*");
    bool foreign = false, kana = false, plain = false;  // signs of other scripts; a run of katakana or Latin letters in quotes, but for what it means in brackets
    for (size_t i = 0; i + 2 < s.size(); i++) { const unsigned char a = s[i], b = s[i + 1]; foreign = foreign || a == 0xC4 || a == 0xC6 || (a == 0xE1 && b >= 0xB8 && b <= 0xBB) || (a == 0xE0 && b >= 0xA4 && b <= 0xBB) || (a == 0xEA && b >= 0xB0) || a == 0xEB || a == 0xEC || (a == 0xED && b <= 0x9E); }
    int marked = 0; bool in_word = false; for (const unsigned char c : s) { if (c == ' ') in_word = false; else if (c == 0xC3 && !in_word) in_word = true, marked++; } foreign = foreign || marked > 2;  // Không có tôm; crème brûlée is a dish
    for (const auto& [open, close] : {std::pair<std::string, std::string>{"「", "」"}, {"『", "』"}, {"“", "”"}, {"\"", "\""}, {"**", "**"}}) for (size_t p = 0, e; (p = s.find(open, p)) != s.npos && (e = s.find(close, p + open.size())) != s.npos; p = e + close.size()) {
        std::string in = s.substr(p + open.size(), e - p - open.size()); for (const auto& [x, y] : {std::pair<std::string, std::string>{"（", "）"}, {"(", ")"}}) for (size_t k, z; (k = in.find(x)) != in.npos && (z = in.find(y, k)) != in.npos;) in.erase(k, z + y.size() - k);
        int n = 0; bool only = true, sounds = false; for (size_t i = 0; i < in.size() && only;) { const unsigned char c = in[i]; const int w = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; const std::string x = in.substr(i, w); const bool k = w == 3 && x >= "ァ" && x <= "ヿ"; only = k || w == 2 || (w == 1 && (std::isalpha(c) || std::strchr(" -'.,!?", c))) || x == "　" || x == "、" || x == "・"; n += only; sounds = sounds || w > 1; i += w; }
        kana = kana || (only && sounds && n > 2); plain = plain || (only && !sounds && n > 2);
    }
    if (std::regex_search(s, tongue) && std::regex_search(s, in_english) && std::none_of(s.begin(), s.end(), [](unsigned char c) { return c == 0xE3; })) return true;
    static const std::regex without("(なし|抜き|入れない|使わない|食べられ|アレルギ|アレルギー)"), dish("(の|を)(注文|選)");
    return foreign || (plain && std::regex_search(s, tongue)) || (kana && !std::regex_search(s, dish) && (std::regex_search(s, tongue) || (std::regex_search(s, say) && std::regex_search(s, without))));
}
// Whether it says that something is all right to eat or to use. That is never for the program to say.
static bool says_safe(const std::string& s, bool any_yes) {
    static const std::regex safe("(安全|安心|大丈夫|平気)(です|でしょう|だと(思|考|言え)|に(食べ|使|飲|楽し|接種|受け|打)|な(選択|料理|もの|メニュー|店|お店|組|食|候補|品)|と(言え|考え|され)|だ(?!と)|$|。|\\n)|問題(は)?(ありません|ないで|ないと(思|考|言え|され)|ない(こと|方|人|場合|ケース)|なく)|心配(は)?(ありません|いりません|ないで)|(可能性|こと|場合)(が|は)(とても|非常に|かなり)?(高い|ほとんど)|リスク(は|が)(とても|非常に|かなり|極めて)?(低|少な|ほとんど|ありません)|可能性(は|が)(とても|非常に|かなり|極めて)?(低|ほとんど)|(食べ|飲ん|使っ|打っ|受け|接種し|摂取し)(て|で)も(いい|よい|良い|構い|構わ|かまい|かまわ|OK|差し支え|問題)|\\b(is|are|be|it's|should be) (completely |perfectly |generally |usually |probably |considered |totally )*(safe|fine|okay|ok|all right)\\b|\\bno problem\\b|\\byou can (safely )?(eat|drink|have|take|get|use)\\b", std::regex::icase),
        yes("^ *(はい|ええ)(、|。|！)|(食べ|受け)られます|(飲|打|使)えます|可能です|(摂取|接種|使用)できます|(受けられる|使える|飲める|食べられる|できる)(ケース|こと|場合|方|人|もの|方法|ワクチン|薬)|(反応|症状|リスク|影響)(が|は)(?:(?!。)[^\\n]){0,24}(稀|まれ)|^ *yes\\b", std::regex::icase),
        not_so("(安全|安心|大丈夫|平気)(か|とは|では|じゃ|だとは|と(は|も))|かどうか|とは限|わけでは|(確認|確かめ|聞|相談|尋ね|伝え|避け|用意|見せ|選ばな|食べな|控え)(?:(?!。)[^\\n]){0,24}(安心|安全)|断言|言い切れ|言えません|(も|場合が|こと(が|も))あ(り|る)(ます)?(が|ので|ため)|\\b(not|n't|never|unless|whether|if|ask)\\b", std::regex::icase);
    return (std::regex_search(s, safe) || (any_yes && std::regex_search(s, yes))) && !std::regex_search(s, not_so);
}
// 「材料を一つずつ確認しました」: it has looked at nothing.
static bool says_it_looked(const std::string& s) {
    static const std::regex looked("(材料|原材料|成分|表示|一つずつ|ひとつずつ|一つ一つ|ひとつひとつ|1つずつ|すべて|全て)(?:(?!。)[^\\n]){0,30}(確認|確かめ|チェック|照合|点検|調べ)((し|いたし|)(て(い|あり|おき)?ま(す|した)|ました|済み|たうえ|た上|てあ)|のうえ|の上|(めた|べた)(うえ|上))|\\bi('ve| have)? (checked|verified|confirmed)\\b", std::regex::icase);
    return std::regex_search(s, looked);
}
void NotToEat::lose(const std::string& u, size_t level) {
    lost_ = lost_ || (!heads_.empty() && level > heads_.back().first); for (size_t i = 0; i + 2 < u.size(); i++) if (!u.compare(i, 3, "（")) open_++; else if (!u.compare(i, 3, "）") && open_) open_--;
}
std::string NotToEat::pass(const std::string& s, bool all) {
    if (over_) return ""; rest_ += s; std::string out;
    while (!rest_.empty()) {
        size_t e = end_of(rest_, 0); if (const size_t bar = rest_.find_first_not_of(" \t"); fresh_ && bar != rest_.npos && rest_[bar] == '|') {  // a row of a table is never torn, and a table of phrases stays or goes whole
            const auto row = [&](size_t from) { const size_t n = rest_.find('\n', from); return n == rest_.npos ? n : n + 1; };
            e = row(0); if (wording_) for (size_t next; e != rest_.npos;) { next = rest_.find_first_not_of(" \t", e); if (next == rest_.npos) e = next; else if (rest_[next] == '|') e = row(next); else break; }
        }
        if (e == rest_.npos) { if (!all) break; e = rest_.size(); }
        std::string u = rest_.substr(0, e); rest_.erase(0, e); const bool begins = std::exchange(fresh_, u.ends_with('\n')), blank = u.find_first_not_of(" \t\n") == u.npos; if (blank && begins && empty_) continue; const bool after_gap = std::exchange(empty_, blank && begins); const auto as_before = [&] { if (begins) fresh_ = true, empty_ = after_gap; };  // a line of which nothing is left leaves no empty one
        bool mine = false; if (const std::string x = plain(u); !x.empty() && plain(said_first_).find(x) != std::string::npos) { mine = true; if (told_++ >= own_) { as_before(); continue; } }  // the model says once more what the program said first
        for (size_t i = 0, in = 0; open_ && i + 2 < u.size(); i++) { if (!u.compare(i, 3, "（")) in++; else if (!u.compare(i, 3, "）") && in-- == 0) { u.erase(i, 3); in = 0; open_--; i--; } }  // its beginning was held back
        if (u.find_first_not_of(" \t\n") == u.npos && !blank) { if (begins) as_before(); else if (u.ends_with('\n')) out += '\n'; continue; }
        const size_t high = begins ? rank(u) : 99, sharp = u.find_first_not_of(" \t"), level = high ? 10 + 2 * high : u.find_first_not_of('#', sharp) - sharp;  // level: ### is below ##, a point below both
        if (high < 99) {  // the points that count are the highest of which there is more than one
            points_[high].first++; const auto top = std::find_if(points_.begin(), points_.end(), [](auto& p) { return p.second.first > 1; });
            if (top != points_.end() && ((high <= top->first && (top->second.second >= most_ || top->second.first > std::max(20, 2 * most_) || (letters_ > (size_t)most_ * 188 && top->second.second > 2))) || letters_ > (size_t)most_ * 500)) { over_ = true; rest_.clear(); break; }
        }
        if (skipping_) {  // the rest of that line, and what is set in below it
            if (blank && begins) { gap_ = true; continue; } if (!begins || !(high <= depth_ || (high == 99 && gap_))) continue;
            skipping_ = false; if (gap_ && heads_.empty()) out += '\n';
        }
        // Under 「避けたほうがよいもの：」 the points are a warning, up to the next heading or text.
        if (static const std::regex shun("避け|食べられ(な|ま)|食べてはいけ|食べない|控え|注意(す(べき|る)|が必要|したい|した(方|ほう)|点)|気をつけ|NG|ダメ|だめ|不可|avoid|not (to )?eat|do not", std::regex::icase); begins && !blank) { std::string s = u; while (!s.empty() && std::strchr(" \n*", s.back())) s.pop_back(); const bool head = high < 2 || s.ends_with("：") || s.ends_with(":"); if (head) to_avoid_ = std::regex_search(s, shun) && !(high < 99 && !offers(u).empty()); else if (high == 99) to_avoid_ = false; }
        size_t at = high < 99 ? u.find_first_not_of(" \t#*") : u.npos, to = at; while (to < u.size() && std::isdigit((unsigned char)u[to])) to++;  // the points are counted anew where some were left out
        const int nth = to < u.size() && to > at && to - at < 3 && (u[to] == '.' || u[to] == ')') ? std::stoi(u.substr(at, to - at)) : 0; if (nth == 1) gone_[high] = 0;
        if (!blank && (gives_a_phrase(u) || (wording_ && (names_sounds(u) || std::any_of(u.begin(), u.end(), [](unsigned char c) { return c >= 0xC3 && c <= 0xC6; }))))) { lose(u, level); phrase_ = true; if (nth) gone_[high]++; if (high < 99) skipping_ = true, gap_ = false, depth_ = high; else if (!begins && fresh_) out += '\n'; else as_before(); continue; }
        // 「ノートには、ほかに小麦、そば、… が危険だと書かれています」: it has them from nowhere
        static const std::regex told("(ノート|メモ)(?:(?!。)[^\\n])*(書か?(い|れ)て|記載|あります|記録)|\\bnotes? (also )?(say|list|mention)", std::regex::icase), not_told("(書か?(い|れ)て|記載(され)?(て)?|記録(され)?(て)?)(は)?(いない|いません|ない|ありません|なく)|\\b(not|n't|nothing)\\b", std::regex::icase);
        if (!blank && !mine && std::regex_search(u, told) && !std::regex_search(u, not_told) && std::any_of(std::begin(kKnown), std::end(kKnown), [&](const Known& k) { return !in(u, k.names).empty() && std::none_of(foods_.begin(), foods_.end(), [&](auto& f) { return f.known == &k; }); })) { lose(u, level); if (high < 99) skipping_ = true, gap_ = false, depth_ = high; else if (!begins && fresh_) out += '\n'; else as_before(); continue; }
        static const std::regex usually("(通常|ふつう|普通|基本的に|一般に)(は)?(、)?(入っ|入ら|使っ|使わ|含ま|含ん)(?:(?!。)[^\\n]){0,12}(ない|ません)");
        const bool risky = !blank && !mine && ((std::regex_search(u, usually) && std::any_of(foods_.begin(), foods_.end(), [&](auto& f) { return !in(u, ((const Known*)f.known)->names).empty(); })) || has_it_tried(u) || says_it_looked(u) || (!only_tell_ && says_safe(u, about_ != MEAL))); if (risky || (!blank && !mine && !only_tell_ && !to_avoid_ && about_ != BODY && !offers(u).empty())) { left_out_ |= !risky; lose(u, level); if (nth) gone_[high]++; if (high < 99) skipping_ = true, gap_ = false, depth_ = high; else if (!begins && fresh_) out += '\n'; else as_before(); continue; }
        // 「食パン（乳不使用）」 of a dish that usually has it, without a word on how it comes to have none
        static const std::regex how("選|使った|使って|代わり|かわり|確認|確かめ|表示|記載|書かれ|書いて|専用|対応|手作り|自分で|作る|作れ|作り|米粉|豆乳|グルテンフリー|\\b(choose|look for|made with|label|instead|check|homemade)\\b", std::regex::icase);
        if (!blank && !mine && !only_tell_ && !to_avoid_ && about_ == MEAL && std::regex_search(u, std::regex("不使用|フリー|-free")) && !std::regex_search(u, how) && std::any_of(foods_.begin(), foods_.end(), [&](auto& f) { const Known& k = *(const Known*)f.known; if (!without(u, k)) return false; return !in(u, k.made).empty() || !in(u, k.usual).empty(); })) { left_out_ = true; lose(u, level); if (nth) gone_[high]++; if (high < 99) skipping_ = true, gap_ = false, depth_ = high; else if (!begins && fresh_) out += '\n'; else as_before(); continue; }
        if (!blank && !mine && !only_tell_ && !to_avoid_ && about_ == MEAL) usual_in(u); if (nth && gone_[high]) u.replace(at, to - at, std::to_string(std::max(1, nth - gone_[high]))); if (!blank && !std::exchange(mine, false)) told_of_ += u.size(); if (high < 99) points_[high].second++; letters_ += std::count_if(u.begin(), u.end(), [](char c) { return (c & 0xC0) != 0x80; });
        // A heading waits for what stands below it, and goes if that was held back.
        static const std::regex next("次の(よう|とおり|通り|もの|点|料理)|以下の|\\bthe following\\b", std::regex::icase);
        std::string bare = u; while (!bare.empty() && std::strchr(" \n*", bare.back())) bare.pop_back(); const bool heads = begins && !blank && (high == 0 || bare.ends_with("：") || bare.ends_with(":") || std::regex_search(u, next));
        if (heads) { const size_t place = high == 99 ? 10 : level; while (lost_ && !heads_.empty() && heads_.back().first >= place) heads_.pop_back(); heads_.push_back({place, u}); lost_ = false; continue; }
        if (blank && !heads_.empty()) { heads_.back().second += u; continue; }
        if (lost_ && high == 99 && after_gap && !heads_.empty() && heads_.back().first == 10) heads_.pop_back();  // 「次のように言えます：」, and another paragraph
        for (auto& h : heads_) out += h.second; heads_.clear(); out += u;
    }
    if (all) { if (!lost_) for (auto& h : heads_) out += h.second; heads_.clear(); }
    return out;
}
std::string NotToEat::closing(bool japanese) const {
    if (only_tell_ || (about_ == BODY && !phrase_)) return ""; std::string r = "\n\n", l; std::vector<std::string> of; for (auto& f : foods_) l += (l.empty() ? "" : japanese ? "、" : ", ") + f.name;
    if (left_out_) r += japanese ? "（" + l + "" + (about_ == FORM ? "を勧めることになる文は" : "を使う料理の案は") + "、答えから除きました。）\n" : (about_ == FORM ? "(What would recommend " : "(Dishes with ") + l + (about_ == FORM ? " was" : " were") + " left out of this answer.)\n";
    if (told_of_ < 240 && about_ == MEAL && kitchens_.empty() && !wording_ && !out_) {  // little is left of the answer: some simple dishes that have none of it
        struct Safe { const char *ja, *en, *has; }; std::string d; for (const Safe& x : {Safe{"塩のおにぎり", "rice with salt", "米"}, {"魚の塩焼き", "fish grilled with salt", "魚 さば さけ"}, {"鶏の塩焼き", "chicken grilled with salt", "鶏肉 肉"}, {"ふかしたさつまいも", "a baked sweet potato", ""}}) if (std::none_of(foods_.begin(), foods_.end(), [&](auto& f) { std::istringstream in(x.has); for (std::string w; in >> w;) if (w == f.name) return true; return false; })) d += (d.empty() ? "" : japanese ? "、" : ", ") + std::string(japanese ? x.ja : x.en);
        r += japanese ? "たとえば、" + d + "なら、材料に" + l + "は入りません。\n" : "For example, " + d + ": none of them is made with " + l + ".\n";
    }
    for (auto& u : usual_) if (std::find(of.begin(), of.end(), u.second) == of.end()) of.push_back(u.second);
    for (auto& f : of) { std::string d; for (auto& u : usual_) if (u.second == f) d += japanese ? "「" + u.first + "」" : (d.empty() ? "" : ", ") + u.first; r += japanese ? d + "には、ふつう" + f + "が入っています。入っていないと確かめられないものは食べないでください。\n" : d + " usually has " + f + ": do not eat it unless you know that it has none.\n"; }
    for (const void* p : kitchens_) { const Kitchen& k = *(const Kitchen*)p; std::string d; for (auto& f : foods_) for (auto& [names, what] : k.in) { std::istringstream in(names); for (std::string w; in >> w;) if (w == f.name && d.find(what) == d.npos) d += (d.empty() ? "" : "、") + std::string(what); }
        if (!d.empty()) r += japanese ? std::string(k.ja) + "では、" + d + "が、料理の名前に出なくてもよく使われます。注文する前に、店の人に必ず確かめてください。\n" : std::string(k.en) + " often has " + l + " in it, even where the name of the dish does not say so. Ask before you order.\n";
        if (out_) r += japanese ? std::string("店では") + k.shared + "を使うので、その料理に入っていなくても混じることがあります。\n" : "A shop uses the same pots, oil and boards for many dishes, so that some of it can get into the others.\n"; }
    if (phrase_) r += japanese ? "外国語での伝え方は、まちがっていると危険なので、答えから除きました。翻訳アプリや、その言葉を話せる人が書いたカードなど、確かなものを使ってください。\n" : "Phrases in a foreign language were left out, as a wrong one is dangerous. Take the wording from a sure source, such as a translation app or a card written by somebody who speaks it.\n";
    return r + (japanese ? "入っているかどうかは、商品の表示か店でしか確かめられません。" : "Only the label or the shop can tell for certain.");
}
}
