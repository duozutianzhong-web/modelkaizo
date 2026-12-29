#include <cstring>
#include <algorithm>
// What a question says outright about a search: that one is wanted, for whom, which page. And whose the lines are that a model wrote.
#include <cstdio>
#include <sstream>
#include <utility>

#include "request.h"

using namespace mk;
static int bad = 0;
static void check(const std::string& is, const std::string& should, const std::string& what) { const bool ok = is == should; std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str()); if (!ok) std::printf("     %s\n  not %s\n", is.c_str(), should.c_str()); bad += !ok; }
static std::string join(const std::vector<std::string>& l) { std::string r; for (auto& x : l) r += (r.empty() ? "" : "|") + x; return r; }

int main() {
    const std::pair<const char*, const char*> lists[] = {
        {"胡蝶しのぶ、冨岡義勇、竈門炭治郎、不死川実弥の4人が出てくる短い物語を書いて。公式の設定を調べてから", "胡蝶しのぶ|冨岡義勇|竈門炭治郎|不死川実弥"}, {"鬼滅の刃の胡蝶しのぶ、冨岡義勇、竈門炭治郎と不死川実弥について調べて", "胡蝶しのぶ|冨岡義勇|竈門炭治郎|不死川実弥"},
        {"『葬送のフリーレン』のフリーレン、フェルン、シュタルクの性格と口調を教えて", "フリーレン|フェルン|シュタルク"}, {"うずまきナルト、うちはサスケ、春野サクラの性格", "うずまきナルト|うちはサスケ|春野サクラ"}, {"「炭治郎」「禰豆子」と「善逸」の口調", "炭治郎|禰豆子|善逸"},
        {"次のキャラを調べて:\n- 胡蝶しのぶ\n- 冨岡義勇: 水柱\n- 竈門炭治郎", "胡蝶しのぶ|冨岡義勇|竈門炭治郎"}, {"次のキャラを調べて\n胡蝶しのぶ\n冨岡義勇\n竈門炭治郎\n物語を書いて", "胡蝶しのぶ|冨岡義勇|竈門炭治郎"}, {"炭治郎と義勇の物語を書いて", "炭治郎|義勇"}, {"炭治郎、善逸の性格", "炭治郎|善逸"}, {"織田信長、明智光秀、豊臣秀吉、徳川家康の生年、没年、幼名、主な戦いを調べて表で比べて", "織田信長|明智光秀|豊臣秀吉|徳川家康"}, {"iPhone 17、Pixel 10、Galaxy S26の画面サイズ、重さ、バッテリー容量、日本での価格を調べて表にして", "iPhone 17|Pixel 10|Galaxy S26"}, {"栗花落カナヲと胡蝶しのぶの性格、能力、年齢", "栗花落カナヲ|胡蝶しのぶ"},
        {"ぼっち・ざ・ろっく！の後藤ひとり、伊地知虹夏、山田リョウについて調べて、物語を書いて。", "後藤ひとり|伊地知虹夏|山田リョウ"},
        {"Write a story with Goku, Vegeta and Frieza in it", "Goku|Vegeta|Frieza"}, {"Compare Python, Java and Rust", "Python|Java|Rust"}, {"iPhone 17とPixel 10の違い", "iPhone 17|Pixel 10"}, {"鬼滅の刃、呪術廻戦、ワンピースの発売日", "鬼滅の刃|呪術廻戦|ワンピース"},
        {"のぞみ、はやぶさ、かがやきの最高速度、営業開始年、編成両数を表にして", "のぞみ|はやぶさ|かがやき"}, {"新幹線のN700S、E5系、E7系について、最高速度、製造年、車両長、定員を調べて", "N700S|E5系|E7系"}, {"路面電車のK3形、K5形を比べたいです。それぞれの定員、製造会社、最高速度、車体の色を教えて", "K3形|K5形"},
        {"モーターのAX-1、AX-2、BX-7の出力、重さ、価格をまとめて", "AX-1|AX-2|BX-7"}, {"ライオン、トラ、ヒョウの体長、寿命、生息地、走る速さを調べて", "ライオン|トラ|ヒョウ"}, {"織田信長、徳川家康、武田信玄の居城、家紋、正室", "織田信長|徳川家康|武田信玄"}, {"棋士の名取康介と名取玲奈の段位と師匠を教えて", "名取康介|名取玲奈"},
        {"双子の歌手、日向ナギと日向ナミの違いは？", "日向ナギ|日向ナミ"}, {"後藤ひとり、伊地知虹夏の担当楽器、性格を表にして", "後藤ひとり|伊地知虹夏"}, {"Tell me about the botanists Hester Lund and Paul Aveling.", "Hester Lund|Paul Aveling"}, {"E5系の最高速度、営業開始年、定員、編成両数を教えて", ""}, {"フランスの首都、人口、面積、公用語、通貨を教えて", ""}, {"高慢と偏見のあらすじ", ""},
        // None of these lists several that are each to be looked up.
        {"鬼滅の刃のキャラを調べて", ""}, {"胡蝶しのぶの性格、口調、関係を調べて", ""}, {"鬼滅の刃、炭治郎の性格", ""}, {"りんご、みかんを使ったレシピ", ""}, {"今日、東京の天気は？", ""}, {"罪と罰の作者は誰", ""}, {"美女と野獣の登場人物の性格", ""}, {"友達と京都に行く", ""}, {"見て、聞いて、考えて書いて", ""}, {"最新の情報を調べて、比較、分析して、まとめて", ""}, {"What is the latest stable version of Rust?", ""}, {"", ""}, {"、、と、", ""}, {"\xE3\x80", ""}};
    for (auto& [q, names] : lists) check(join(listed(q).names), names, std::string("listed: ") + q);
    for (const char* q : {"『葬送のフリーレン』のフリーレン、フェルンの性格", "葬送のフリーレンに出てくるフリーレン、フェルン、シュタルク", "葬送のフリーレンのフリーレン、フェルン、シュタルク"}) check(join(listed(q).works), "葬送のフリーレン", std::string("the title of a work is not the one it is named after: ") + q);

    for (const char* q : {"胡蝶しのぶの性格は？", "このキャラを教えて", "鬼滅の刃 胡蝶しのぶ プロフィール 設定", "Goku personality and powers", "架空太郎は誰？"}) check(about_someone(q) ? "1" : "0", "1", q);
    for (const char* q : {"東京スカイツリーの高さと開業した年", "キャラメルの作り方", "Rustについて教えて", "日本の首相は誰？", "この人は誰？", "What is the population of Tokyo?"}) check(about_someone(q) ? "1" : "0", "0", q);
    for (auto [q, n] : {std::pair("鬼滅の刃の胡蝶しのぶの性格を教えて", "胡蝶しのぶ"), {"のび太は誰？", "のび太"}, {"胡蝶しのぶの公式の設定を調べて", "胡蝶しのぶ"}, {"大谷翔平選手の経歴", "大谷翔平"}, {"この間、田中花子さんって誰と聞かれた", "田中花子"}, {"アメリカの大統領は誰", ""}, {"性格を教えて", ""}, {"Who is Goku?", ""}, {"「枕草子」を書いたのは誰？", ""}, {"電話を発明したのは誰", ""}, {"最初に月へ行ったのは誰？", ""}, {"いま歌ってるのは誰", ""}, {"朝倉はるのは誰？", "朝倉はるの"}, {"しのは誰？", ""}}) check(someone(q), n, q);
    check(speaks_of("つゆり 栗花落 カナヲ は…", "栗花落カナオ") && speaks_of("斎藤飛鳥は", "齋藤飛鳥") && !speaks_of("鈴木太郎は俳優", "架空院太郎丸") && !speaks_of("", "のび太") ? "1" : "0", "1", "a name written nearly like that is he");
    for (const char* q : {"公式の設定を調べてから物語を書いて", "調べた上で書いて", "検索して", "コードギアスのルルーシュを調べて", "この文化を調べて", "調べてもらえますか", "I want you to look up Goku", "Search for the newest phone", "Write a story, but find out who they are first"}) check(std::to_string(wants_search(q)), "1", std::string("a search is ordered: ") + q);
    for (const char* q : {"物語を書いて", "調べないで答えて", "検索せずに書いて", "調べても分からない", "自分で調べている", "このコードを調べて", "添付のファイルを調べて", "Do not look up anything", "How to look up a word", "a story about the search for gold", ""}) check(std::to_string(wants_search(q)), "0", std::string("none is: ") + q);

    // Whom the model says a question is about, in the words of the conversation.
    struct Asked { std::vector<std::string> texts, about, lines; const char* is; };
    for (const Asked& x : std::vector<Asked>{
        {{"スピッツ・ミスチル・サザンの結成年を調べて"}, {"スピッツ", "ミスチル", "サザンオールスターズ"}, {}, "スピッツ|ミスチル|サザン"},
        {{"ニュートンとライプニッツ、微積分はどちらが先？"}, {"アイザック・ニュートン", "ゴットフリート・ライプニッツ", "微積分の発見の時期"}, {}, "ニュートン|ライプニッツ"},
        {{"Compare the Sony WH-1000XM6 and the Bose QuietComfort Ultra: weight"}, {"Sony WH-1000XM6", "Bose QuietComfort Ultra Headphones"}, {}, "Sony WH-1000XM6|Bose QuietComfort Ultra"},
        {{"トヨタのプリウス vs ホンダのインサイト 燃費"}, {"トヨタ プリウス", "ホンダ インサイト"}, {}, "プリウス|インサイト"},
        {{"この3人の代表作を調べて", "はい。", "好きな作家は芥川龍之介、太宰治です。"}, {"芥川龍之介", "太宰治", "川端康成"}, {}, "芥川龍之介|太宰治"},
        {{"夏目漱石の「こころ」と「三四郎」のあらすじ"}, {"夏目漱石"}, {"夏目漱石 こころ あらすじ", "夏目漱石 三四郎 あらすじ"}, "こころ|三四郎"},
        {{"「けいおん！」の唯と澪と律って、何の楽器？"}, {"琴吹紬"}, {"けいおん！ 唯 澪 律 楽器"}, "唯|澪|律"},
        {{"西郷、大久保の関係を調べて"}, {"西郷隆盛", "大久保利通"}, {}, "西郷|大久保"}, {{"けいおんの唯と澪って何の楽器？"}, {"平沢唯", "秋山澪"}, {}, "唯|澪"},
        {{"大谷翔平の今年の成績と年俸を調べて"}, {"大谷翔平"}, {"大谷翔平 成績", "大谷翔平 年俸"}, ""},
        {{"大谷翔平の成績と年俸を調べて"}, {"-"}, {"大谷翔平 2026"}, ""},
        {{"アオイ、ハルトの性格を調べて"}, {}, {}, "アオイ|ハルト"},
        {{"進撃の巨人のエレン ミカサ アルミン 身長"}, {"進撃の巨人", "エレン・イェーガー", "ミカサ・アッカーマン", "アルミン・アルレルト"}, {}, "エレン|ミカサ|アルミン"},
        {{"おでんの大根とこんにゃくの下ごしらえ"}, {"大根", "こんにゃく", "おでん", "下処理", "下ごしらえ"}, {}, "大根|こんにゃく"},
        {{"アオイ、ハルト、ミナトの性格を調べて"}, {"星の船のアオイ", "ハルト", "ミナトの性格"}, {}, "アオイ|ハルト|ミナト"}, {{"エレン ミカサ アルミン 身長"}, {"エレン・イェーガー", "ミカサ・アッカーマン"}, {}, "エレン|ミカサ"},
    }) check(join(asked_about(x.texts, x.about, x.lines).names), x.is, "asked about: " + x.texts[0]);
    { Listed w = asked_about({"スピッツ・サザンの結成年"}, {"スピッツ", "サザンオールスターズ"}, {}); const Shares s = share_out(w, "結成年", {"スピッツ 結成 年", "サザンオールスターズ 結成 年"}); check(join(s.of[1]) + "/" + join(s.rest), "サザンオールスターズ 結成 年/", "a line with the fuller name is his"); }
    // Whom each line of a page is about.
    struct Page { const char *what, *title, *text; std::vector<std::string> names, works; size_t found_for; const char* is; };
    for (const Page& p : std::vector<Page>{
        {"a page about several", "星の船 登場人物", "アオイは慎重。\n無口でもある。\nハルトは短気。\n船長の大門ゴウは豪快。", {"水城アオイ", "桐島ハルト"}, {}, 1, "アオイは慎重。/無口でもある。; ハルトは短気。; 船長の大門ゴウは豪快。"},
        {"a page about another", "ハルト（星の船）", "短気である。\n「アオイ様、起きて」が口癖。", {"アオイ", "ハルト"}, {"星の船"}, 0, "; 短気である。/「アオイ様、起きて」が口癖。; "},
        {"the work is named after one", "旅するアオイ あらすじ", "「旅するアオイ」は全8巻。\nハルトは短気。", {"アオイ", "ハルト"}, {"旅するアオイ"}, 0, "; ハルトは短気。; 「旅するアオイ」は全8巻。"},
        {"somebody nobody asked for", "ゴウ（旅するアオイ）", "豪快である。", {"アオイ", "ハルト"}, {"旅するアオイ"}, 0, "; ; "},
        {"a name within a name", "カメラ ルミナプロ", "重さは790g。", {"ルミナ", "ルミナプロ"}, {}, 0, "; 重さは790g。; "},
        {"entries, and one of another", "人物", "## アオイ\n慎重。\n## ゴウ\n豪快。\n## ハルト\n短気。", {"アオイ", "ハルト"}, {}, 0, "## アオイ/慎重。; ## ハルト/短気。; "},
        {"a table", "比較", "|名前|重さ|\n|---|---|\n|AX-1|1kg|\n|AX-2|2kg|", {"AX-1", "AX-2"}, {}, 0, "|名前|重さ|/|---|---|/|AX-1|1kg|; |名前|重さ|/|---|---|/|AX-2|2kg|; "},
        {"of others in a table", "登場人物", "|名前|性格|\n|---|---|\n|水城レン|慎重。桐島ハルカの幼なじみ|\n||朝に弱い|\n|大門ゴウ|水城レンの師匠|\n|桐島ハルカ|短気|", {"水城レン", "桐島ハルカ"}, {}, 0, "|名前|性格|/|---|---|/|水城レン|慎重。桐島ハルカの幼なじみ|/||朝に弱い|; |名前|性格|/|---|---|/|桐島ハルカ|短気|; |名前|性格|/|---|---|/|大門ゴウ|水城レンの師匠|"},
        {"a part of a table for each", "登場人物", "|名前|水城レン|\n|年齢|17|\n|名前|大門ゴウ|\n|年齢|52|\n|名前|桐島ハルカ|\n|年齢|19|", {"水城レン", "桐島ハルカ"}, {}, 0, "|名前|水城レン|/|年齢|17|; |名前|桐島ハルカ|/|年齢|19|; |名前|大門ゴウ|/|年齢|52|"},
        {"what others are to him", "水城レン", "|年齢|17|\n|幼なじみ|桐島ハルカ|", {"水城レン", "桐島ハルカ"}, {}, 0, "|年齢|17|/|幼なじみ|桐島ハルカ|; ; "},
        {"a table without a frame", "比較", "機種|重さ\nAX-1|1kg\nAX-1 Pro|3kg\nBX-2|2kg", {"AX-1", "BX-2"}, {}, 0, "機種|重さ/AX-1|1kg; 機種|重さ/BX-2|2kg; 機種|重さ/AX-1 Pro|3kg"},
        {"titles", "登場人物", "水城隊長は慎重。\nドクター・ハルカは短気。\nレンコーチは17歳。\n桐島先輩は19歳。\n沖田先生は音楽の教師。", {"水城レン", "桐島ハルカ"}, {}, 0, "水城隊長は慎重。/レンコーチは17歳。; ドクター・ハルカは短気。/桐島先輩は19歳。; 沖田先生は音楽の教師。"},
        {"asked for with a title", "登場人物", "水城レンは慎重。\n大門先生は豪快。\n桐島ハルカは短気。", {"水城先生", "桐島さん"}, {}, 0, "水城レンは慎重。; 桐島ハルカは短気。; 大門先生は豪快。"},
        {"other names", "登場人物", "水城レン（通称ミズキン、17歳）は見習い。\n桐島春香（きりしま はるか）は船大工。\nミズキンは慎重。\nきりしまはるかは短気。", {"水城レン", "桐島春香"}, {}, 0, "水城レン（通称ミズキン、17歳）は見習い。/ミズキンは慎重。; 桐島春香（きりしま はるか）は船大工。/きりしまはるかは短気。; "},
        {"other names in English", "Crew", "Edda \"Sparrow\" Fenn is a smuggler.\nDr. Quist, also known as \"Compass\", is 31.\nSparrow is stubborn.\nCompass is calm.", {"Edda Fenn", "Marlo Quist"}, {}, 0, "Edda \"Sparrow\" Fenn is a smuggler./Sparrow is stubborn.; Dr. Quist, also known as \"Compass\", is 31./Compass is calm.; "},
        {"an entry of a list for each", "水城レンほか登場人物の紹介", "- 水城レン（17歳）慎重\n- 大門ゴウ（52歳）水城レンの師匠\n  - 豪快\n- 桐島ハルカ（19歳）短気", {"水城レン", "桐島ハルカ"}, {}, 0, "- 水城レン（17歳）慎重; - 桐島ハルカ（19歳）短気; - 大門ゴウ（52歳）水城レンの師匠/  - 豪快"},
        {"a list of what he is", "登場人物", "水城レンは見習い。\n- 特技：早起き\n- 幼なじみ：桐島ハルカ\n桐島ハルカの話し方\n- 一人称：私\n- 語尾：〜です", {"水城レン", "桐島ハルカ"}, {}, 0, "水城レンは見習い。/- 特技：早起き/- 幼なじみ：桐島ハルカ; 桐島ハルカの話し方/- 一人称：私/- 語尾：〜です; "},
        {"both side by side", "比較", "|項目|AX-1|AX-2|\n|---|---|---|\n|重さ|1kg|2kg|", {"AX-1", "AX-2"}, {}, 0, "|項目|AX-1|/|---|---|/|重さ|1kg|; |項目|AX-2|/|---|---|/|重さ|2kg|; "},
        {"brothers", "樫村宗二", "代表作は枯野。\n兄は教師になった。", {"樫村宗一", "樫村宗二"}, {}, 0, "; 代表作は枯野。; 兄は教師になった。"},
        {"a nickname", "人物", "柚木カリンは20歳で、ユズっちと呼ばれる。\nマサ兄は28歳。\nカリンの頬にほくろがある。", {"ユズっち", "マサ兄"}, {}, 0, "柚木カリンは20歳で、ユズっちと呼ばれる。/カリンの頬にほくろがある。; マサ兄は28歳。; "},
        {"who is only spoken of", "ハルト（星の船）", "アオイの弟子であり、慎重。\nアオイの性格は短気。", {"アオイ", "ハルト"}, {"星の船"}, 0, "アオイの性格は短気。; アオイの弟子であり、慎重。; "},
        {"nor after a gap", "星の船 登場人物", "ハルトは短気。\n...\n口調は丁寧で、同い年のハルトには厳しい反面、師匠のアオイは甘やかす。", {"アオイ", "ハルト"}, {}, 0, "; ハルトは短気。/...; 口調は丁寧で、同い年のハルトには厳しい反面、師匠のアオイは甘やかす。"},
        {"two in a title: the first", "アオイとは？ ハルトの姉、星の船の船長", "20歳で慎重。", {"アオイ", "ハルト"}, {}, 1, "20歳で慎重。; ; "},
        {"the fuller name", "軽音部", "平沢唯はギター。\n秋山澪はベース。\n唯一の後輩は中野梓。", {"唯\n平沢唯", "澪\n秋山澪"}, {}, 0, "平沢唯はギター。; 秋山澪はベース。; 唯一の後輩は中野梓。"},
        {"a page of one that speaks of another", "ハルト（星の船）", "短気である。\n怒ると怖いのはアオイで、声が低い。\nアオイを姉と慕う。\n歌ならアオイ、絵ならミナトが上手。", {"アオイ", "ハルト", "ミナト"}, {"星の船"}, 1, "怒ると怖いのはアオイで、声が低い。; 短気である。/アオイを姉と慕う。; ; 歌ならアオイ、絵ならミナトが上手。"},
        {"a line that turns to another", "星の船 登場人物", "アオイは慎重。\n性格は穏やか。\n副長は怒りっぽい。\n18歳である。", {"アオイ", "ハルト"}, {}, 0, "アオイは慎重。/性格は穏やか。; ; 副長は怒りっぽい。/18歳である。"},
        {"and in English", "Painters", "Ilsa Marrow trained as a glazier.\nShe was born in Lorn.\nThe old teacher was a drinker.", {"Ilsa Marrow", "Tobin Quill"}, {}, 0, "Ilsa Marrow trained as a glazier./She was born in Lorn.; ; The old teacher was a drinker."},
        {"a table on his own page with a line of his name", "桐島ハルトの紹介", "|項目|内容|\n|---|---|\n|試験|落ちた|\n|ハルト|けがをした|\n|転機|師匠と話した|", {"水城アオイ", "桐島ハルト"}, {}, 1, "; |項目|内容|/|---|---|/|試験|落ちた|/|ハルト|けがをした|/|転機|師匠と話した|; "},
        {"the reading of his name before what is done to him", "星の船 登場人物", "ハルト(はると)は剣士。\nアオイ (あおい)と対決し、腹を貫かれて死亡。\nアオイ(あおい)\n口数が少ない。", {"アオイ", "ハルト"}, {}, 0, "アオイ(あおい)/口数が少ない。; ハルト(はると)は剣士。/アオイ (あおい)と対決し、腹を貫かれて死亡。; "},
        {"a scene with him is told of another", "星の船 登場人物", "# アオイと戦い\n腹を貫かれて死亡。\n# アオイとは\n剣士である。", {"アオイ", "ハルト"}, {}, 0, "# アオイとは/剣士である。; ; "},
        {"and with his name as a link", "星の船 登場人物", "上弦のアオイが登場。\n[アオイ](https://a.example/x) (あおい)と対決し、腹を貫かれて死亡。\nそのあと生まれ変わった。\n[アオイ](https://a.example/x)は無口。", {"アオイ", "ハルト"}, {}, 0, "上弦のアオイが登場。/[アオイ](https://a.example/x)は無口。; ; [アオイ](https://a.example/x) (あおい)と対決し、腹を貫かれて死亡。/そのあと生まれ変わった。"},
        {"a title with a fight against him", "桜木カナの名言・アオイ戦まとめ", "身長は156cm。\nアオイは氷で攻撃する。", {"アオイ", "ハルト"}, {}, 0, "アオイは氷で攻撃する。; ; 身長は156cm。"},
        {"a sentence that ends with the one it is about", "「星の船」水城しのの紹介", "家族を失い、鬼であるアオイを警戒する水城しの。\nアオイは薬を作る。", {"アオイ", "ハルト"}, {}, 0, "アオイは薬を作る。; ; 家族を失い、鬼であるアオイを警戒する水城しの。"},
        {"also between two about him", "「星の船」水城しのの紹介", "アオイは医者です。ただ、家族を失い、アオイを警戒する水城しの。アオイは薬を作る。\nアオイは無口。それでも優しい。", {"アオイ", "ハルト"}, {}, 0, "アオイは医者です。/アオイは薬を作る。/アオイは無口。それでも優しい。; ; ただ、家族を失い、アオイを警戒する水城しの。"},
        {"the same at the begin of a passage", "星の船 登場人物", "病にかかり、アオイが治した。\n冷たくあたる。\n命令でアオイ(あおい)の館を襲い、倒されて死亡。", {"アオイ", "ハルト"}, {}, 0, "; ; 病にかかり、アオイが治した。/冷たくあたる。/命令でアオイ(あおい)の館を襲い、倒されて死亡。"},
        {"somebody else is spoken of who is not named", "星の船 登場人物", "アオイは剣士。\n命令でアオイ(あおい)の館を襲い、倒されて死亡。\nその後、生まれ変わった。\nアオイは無口。\n病にかかり、アオイが治した。\nアオイは18歳。\nその後、アオイが勝った。\nアオイを慕う者も多い。\n身長は160cm。", {"アオイ", "ハルト"}, {}, 0, "アオイは剣士。/アオイは無口。/アオイは18歳。/その後、アオイが勝った。/アオイを慕う者も多い。/身長は160cm。; ; 命令でアオイ(あおい)の館を襲い、倒されて死亡。/その後、生まれ変わった。/病にかかり、アオイが治した。"},
        {"English", "Painters", "Ilsa Marrow trained as a glazier.\nQuill had no training.\nEdda Fenn, their teacher, painted portraits.", {"Ilsa Marrow", "Tobin Quill"}, {}, 0, "Ilsa Marrow trained as a glazier.; Quill had no training.; Edda Fenn, their teacher, painted portraits."},
        {"a field in bold is no heading of another", "登場人物", "## アオイ(あおい)\n**CV：水城レン**\n氷で攻撃する。\n強い相手には興味を持つ。\n**最終巻で生存**\n医者になった。\n### アオイの特徴\n無口。\n### 氷の技\n1. 壱：吹雪", {"アオイ", "ハルト"}, {}, 0, "## アオイ(あおい)/**CV：水城レン**/氷で攻撃する。/強い相手には興味を持つ。/**最終巻で生存**/医者になった。/### アオイの特徴/無口。/### 氷の技/1. 壱：吹雪; ; "},
        {"named in the part of another", "登場人物", "## アオイ\n無口。\n## 大門ゴウ\nアオイは弟子である。\n怪力。\n...\nアオイが修行中は眠っていた。\n目を覚ました。", {"アオイ", "ハルト"}, {}, 0, "## アオイ/無口。/アオイは弟子である。; ; アオイが修行中は眠っていた。/目を覚ました。"},
    }) { const Owned o = owned(p.title, {p.text}, p.names, p.works, p.found_for); std::string is; const auto add = [&](const std::vector<std::string>& l) { std::string x = join(l); while (!x.empty() && x.back() == '\n') x.pop_back(); std::replace(x.begin(), x.end(), '\n', '/'); is += x; }; for (auto& l : o.of) add(l), is += "; "; add(o.nobody); check(is, p.is, std::string("whose line: ") + p.what); }

    // Of what has no clear owner only what says at least whom it speaks of is shown: anything else would be given to one of them.
    for (auto& [text, shown] : std::vector<std::pair<std::string, std::string>>{
        {"## 水城レン\n...\n力を操る。\nアオイとの対決に敗れて死亡。\n## 大門ゴウ\n画家として活躍し、アオイを描き続けている。", "## 水城レン/.../## 大門ゴウ/画家として活躍し、アオイを描き続けている。"},
        {"身長は156cm。\n大門ゴウは豪快。\n18歳である。", "大門ゴウは豪快。/18歳である。"}, {"## アオイ\n無口。\n## 大門ゴウ\n豪快。\n...\nアオイとの対決に敗れて死亡。\n力を操る血鬼術は、使い勝手がよい。\n命令でアオイ(あおい)の館を襲い、倒された。", ""}, {"二人は幼なじみ。\n無口。\n## 大門ゴウ", "二人は幼なじみ。/## 大門ゴウ"}, {"## 最後まで生存\nアオイを描いている。\n### 剣士：水城レン(みずき)\n無口。", "## 最後まで生存/### 剣士：水城レン(みずき)/無口。"}, {"無口。\n16歳。", "無口。/16歳。"}, {"アオイは慎重。\n...\n今も画家で、アオイを描いている。\n無口。\n## 大門ゴウ\n豪快。", "## 大門ゴウ/豪快。"}, {"|名前|年齢|\n|---|---|\n|大門ゴウ|52|", "|名前|年齢|/|---|---|/|大門ゴウ|52|"},
    }) { std::string is = join(owned("登場人物一覧", {text}, {"アオイ", "ハルト"}, {}, 0).shown); while (!is.empty() && is.back() == '\n') is.pop_back(); std::replace(is.begin(), is.end(), '\n', '/'); check(is, shown, "what of nobody is shown"); }

    const char* const before = "東京 人口 胡蝶しのぶ 鬼滅の刃 性格 Goku";
    for (const char* q : {"大阪の人口は現在何人？", "大阪は？", "冨岡義勇は？", "What about Osaka?", "もう一度、大阪を調べて"}) check(std::to_string(asks_anew(q, before)), "1", std::string("asks about something else: ") + q);
    for (const char* q : {"もっと詳しく", "もう一度調べて", "もう一度検索して", "詳細を説明して", "胡蝶しのぶの家族は？", "この4人で物語を書いて", "4人の物語を書いて", "その人の身長は？", "Tell me more", "Search again", "How tall is he?", "More about Goku", ""}) check(std::to_string(asks_anew(q, before)), "0", std::string("about the same: ") + q);

    for (const char* q : {"# 全員が出る場面（オリジナルシーン）", "### 【オリジナル場面】全員が出る場面", "# 【場面】STARRYに集まる夜", "## 物語", "**本編**", "【物語】", "## The story", "# Scene 1"}) check(std::to_string(heads_story(q)), "1", std::string("the story begins: ") + q);
    for (const char* q : {"# 鬼滅の刃 主要5キャラクター 設定まとめ", "## 1. 竈門炭治郎", "## 物語の登場人物", "**1. ダミアン・デズモンド**", "- 物語の主人公", "**性格：** 物語が進むと変わる。", "この場面では", "## Characters of the story", "---", ""}) check(std::to_string(heads_story(q)), "0", std::string("it does not yet: ") + q);
    for (const char* q : {"調べて、設定をまとめてから物語を書いて", "登場人物を整理して", "Summarize the characters, then write a story"}) check(std::to_string(gathers(q)), "1", std::string("the settings, too: ") + q);
    for (const char* q : {"炭治郎 一人称 口調", "善逸 話し方", "Tanjiro speech style"}) check(std::to_string(speaks(q)), "1", std::string("how somebody speaks: ") + q);
    for (const char* q : {"炭治郎 性格 設定", "Tanjiro age"}) check(std::to_string(speaks(q)), "0", std::string("something else: ") + q);
    for (const char* q : {"続きを書いて", "続き。敵が来る。", "物語を書け", "設定を調べて、物語を書いて", "Write a story", "Go on."}) check(std::to_string(asks_for_text(q)), "1", std::string("asks for the text: ") + q);
    for (const char* q : {"海辺の灯台守の短い話を書いて。", "雨の日に傘を貸す少女の話を短く書いて。", "俺が竜を拾う短編を書いて。", "雪の村に届いた荷物の話を書いて。", "怖い話を作って", "子どもが寝る前に読む話を考えて", "狐と狸の話を、優しい文体で書いてください", "海賊の掌編を一つ書いてほしい", "桃太郎みたいな昔話を作って", "猫の童話を書いて"}) check(std::to_string(tale(q)), "1", std::string("a tale: ") + q);
    for (const char* q : {"昨日の会議の話を書いて", "電話を書いて残して", "さっきの電話の話を書いておいて", "母との会話を書いて", "今日の話を日記に書いて", "この話を英語で書いて", "上の話をまとめて書いて", "私の仕事の話を書いて残して", "短編映画のおすすめは？", "昔話で有名な桃太郎の発祥地は？", "祖母の世話を考えてくれる施設は？", "田中さんの話を議事録に書いて", "先週の打ち合わせの話を書いて", "話を戻して、見積もりを書いて", "手話を考えた人は誰？", "その話を短く書いて"}) check(std::to_string(tale(q)), "0", std::string("no tale: ") + q);
    for (const char* q : {"いま何時？", "今何時ですか", "３０分後に薬を飲むって教えて", "三時間後の時刻は？", "あとで18時に電話する", "10分たったら知らせて", "What time is it?", "in 20 minutes", "an hour ago I ate; 2 hours from now?"}) check(std::to_string(asks_clock(q)), "1", std::string("needs the time: ") + q);
    {   // in a text that was pasted it is no question; at its end it is
        std::string page = "次の文章を要約して\n\n" + std::string(300, 'x') + "\n"; for (int i = 0; i < 60; i++) page += "彼は30分後に駅へ着いた。それから歩いた。\n"; check(std::to_string(asks_clock(page + "これは物語の一部です。" + std::string(600, 'x'))), "0", "a pasted text does not ask what time it is"); check(std::to_string(asks_clock(page + std::string(700, 'x') + "\n\nところで、いま何時？")), "1", "but what stands behind it does");
        check(std::to_string(asks_clock("今何時？ あと、次の文章を要約して。\n\n" + page)), "1", "and what stands before it"); check(std::to_string(asks_clock(page + std::string(700, 'x') + "\n今何時？")), "1", "今何時？ behind it");
    }
    for (const char* q : {"30分間煮る", "会議は何時から？", "明日の10時に会議", "東京から大阪まで何時間？", "あとで読む", "2時間の映画", "How long does it take?"}) check(std::to_string(asks_clock(q)), "0", std::string("does not need the time: ") + q);
    for (const char* q : {"その小説の作者は？", "去年書いた小説は？", "明日の予定は？", "調べて、設定をまとめてから物語を書いて", "Who is the author?"}) check(std::to_string(asks_for_text(q)), "0", std::string("asks for something else: ") + q);
    {   const std::string sheet = "# 設定\n## 世界\n- 季節：二月\n## 瀬名廉太（主人公）\n- 年齢：24歳\n- 一人称：俺。口調：ぞんざい。\n- 台詞の例：「朝まで待てるか」\n## 久世夜光\n- 一人称：わたくし。\n", now = "夜光が笑った。";
        check(cast_of({"物語を書いて", sheet}, now, 6000), "- 久世夜光：一人称：わたくし。\n- 瀬名廉太：一人称：俺。口調：ぞんざい。\n", "who is in the story, out of the user's sheet"); check(cast_of({"物語を書いて", "鴉：一人称はオレ様。\n続きを書いて"}, "", 6000), "- 鴉：一人称はオレ様。\n", "in one line"); check(cast_of({"物語を書いて", "口調が違う"}, "", 6000), "", "nobody's settings"); check(cast_of({sheet}, now, 60), "- 久世夜光：一人称：わたくし。\n", "no more than is wanted"); }
    {   // which answers of a long talk are the text of its story
        struct Turn { const char *q, *is; }; const auto talk = [&](std::vector<Turn> l) { std::vector<std::string> before; for (auto& [q, is] : l) { const StoryTalk t = story_talk(before, q); check(t.manner ? "manner" : t.blames ? "blames" : t.amends ? "amends" : t.anew ? "anew" : t.writes ? "writes" : "-", is, std::string("in the talk about a story: ") + q); before.push_back(q); } };
        talk({{"もし瀬名廉太が影喰い側に金を出していたら、というもしもの物語を、先にネットで調べてから書いて。", "writes"}, {"人物の話し方と設定を調べ直して、直して。", "anew"}, {"ここまでをノートにまとめて", "-"}, {"続けて", "-"}, {"なぜ廉太は証文を持っているの？", "-"}, {"廉太の年齢は？", "-"}, {"灯守隊の本部はどこ？", "-"}, {"瀬名廉太：一人称は俺。灯守隊：影喰いを狩る。", "-"}, {"この設定のとおりに、頭から書き直して", "anew"},
            {"筋が通っていない。どうして廉太が狩人の本部に出入りしたり、証文を持ち歩いたりするの？", "blames"}, {"まだ話がおかしい。人物の立場もばらばらだ", "blames"}, {"口調が違う", "manner"}, {"続きを書いて", "writes"}, {"続けて", "writes"}, {"東京の天気は？", "-"}, {"さっきとほとんど同じだ", "blames"}, {"「狼煙」の意味が分からない", "-"}, {"Obsidianのノートを修正して", "-"}, {"お礼のメールを書いて", "-"}, {"書き直して", "-"}});
        for (const char* q : {"漁師と人魚の短い物語。漁師は二十日の間、人魚のことを村の誰にも話さない。", "船長と密航した少年の短い小説。航海は九日、船賃は金貨四枚。", "雨の図書館が舞台の短い小説", "探偵が主人公の短い話\n名前は凪", "猫の探偵の短い童話。猫は本が好き。", "剣を捨てた騎士の短い物語。「なぜ捨てた？」と聞かれる場面から。", "姉妹が営む銭湯の話、600字程度", "海賊と医者の短い物語。二人は兄弟だが、それを知らない。"}) check(names_story(q) ? "1" : "0", "1", std::string("a story that is only named: ") + q);
        for (const char* q : {"この短い小説。どう思う？", "昨日読んだ、漁師と人魚の短い物語。作者が分からない。", "漁師と人魚の短い物語。これの感想", "漁師と人魚の短い物語は古い", "好きなのは人魚の短い物語。", "『人魚の夜』は漁師の短い物語。", "短い話。", "漁師と人魚の短い物語はありますか", "漁師と人魚の短い物語。英語に翻訳して", "校長先生の長い話。", "結婚式のスピーチで使える短い話。", "この物語の要約、400字で", "太宰治の短い小説でおすすめは？", "宮沢賢治の短い童話。", "上司の短い話。", "鶴の恩返しの話を300字で", "漁師と人魚の短い物語。朗読して", "漁師と人魚の短い物語。登場人物を一覧にして"}) check(names_story(q) ? "1" : "0", "0", std::string("no story is wanted: ") + q);
        talk({{"漁師と人魚の短い物語。漁師は秘密を持つ。", "writes"}, {"続きを書いて", "writes"}, {"口調が違う", "manner"}, {"書き直して", "anew"}, {"漁師の名前は？", "-"}, {"ここまでをノートにまとめて", "-"}});
        talk({{"漁師と人魚の短い物語。「海」というノートに保存して", "writes"}, {"話がおかしい", "blames"}});
        talk({{"東京の人口は？", "-"}, {"漁師と人魚の短い物語。", "-"}});  // only at the beginning
        talk({{"東京の人口は？", "-"}, {"意味が分からない。めちゃくちゃだ", "-"}, {"このコードを直して", "-"}, {"猫の童話を書いて", "writes"}, {"もう一度書いて", "anew"}, {"この話、矛盾してない？", "-"}, {"Rewrite it.", "anew"}, {"It makes no sense.", "blames"}, {"その小説の作者は？", "-"}});
        talk({{"短い物語を書いて。雪の夜に古い時計が鳴り出す話", "writes"}, {"この物語のあらすじを「時計」というノートに書いておいて", "-"}, {"続きを書いて", "-"}, {"ノートを拾う物語を書いて", "writes"}, {"この物語をノートに書いておいて", "-"}, {"短い物語を書いて、「夜」というノートに保存して", "writes"}, {"この物語の続きを書いて、ノートに足して", "writes"}});
        for (const char* q : {"主人公の名前を健太に変えて", "誤字を直して", "最後の場面だけ直して", "結末をハッピーエンドに変えて", "タイトルを変えて", "「私」を「僕」に直して", "3行目の「言った」を「叫んだ」に直して", "英語に直して", "敬体に直して", "もっと短くして", "会話を増やして", "二つ目の場面をもう少し長くして", "最後の場面だけ書き直して", "灯台の色を変えて", "Fix the typos.", "Make it shorter."}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "amends"}, {"書き直して", "anew"}});
        // The title or one scene is to be written again: the story stays. "From the first scene" is all of it.
        for (const char* q : {"タイトルを書き直して", "タイトルを作り直して", "最後の場面を書き直して", "最後の場面をもっと怖く書き直して", "冒頭を書き直して", "結末を考え直して", "二つ目の場面を書き直して", "第三章を書き直して", "二つ目の場面から書き直して", "後半を書き直して", "主人公の名前を考え直して", "二人が会う場面を書き直して", "この場面を書き直して", "書き出しの一文を書き直して", "結末が意味不明。結末を書き直して", "3行目を書き直して"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "amends"}, {"書き直して", "anew"}});
        for (const char* q : {"ここまでの指摘を全部入れて、最初の場面から作り直して。", "最初の場面から書き直して", "第一章から書き直して", "冒頭から書き直して", "最初から全部作り直して", "作り直して", "物語を作り直して", "話を練り直して", "全部の場面を書き直して", "どの場面も書き直して", "すべての場面を作り直して", "一章から書き直して", "結末を変えて最初から書き直して", "頭から考え直して"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "anew"}});
        for (const char* q : {"口調を書き直して", "登場人物の台詞を書き直して", "見張り番の話し方だけを考え直して"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "manner"}, {"書き直して", "anew"}});
        for (const char* q : {"直して", "修正して", "設定を直して", "この話を直して", "頭から書き直して。もっと長く", "もう一度書いて"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "anew"}});
        for (const char* q : {"話がめちゃくちゃ。最後の場面も意味不明", "つじつまが合わない。名前も違っている", "設定がおかしい。もっとよく調べて", "口調が違う。もっと設定どおりに", "さっきと同じだ。もっと変えて", "設定を間違えている"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "blames"}});  // a detail is named beside it
        for (const char* q : {"書き直してもらえる？", "最初から書き直してくれませんか？", "書き直しをお願いできますか？", "書き直してほしい", "もう一回", "もう一度お願いします", "もう一回、お願い！", "最初からお願い", "違う話にして", "別の展開にして"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "anew"}});
        for (const char* q : {"全然ダメ。最初から", "これじゃだめだ", "全然だめ"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "blames"}});
        for (const char* q : {"書き直したほうがいい？", "書き直す前に、問題点を挙げて", "矛盾が多いので、書き直す前に問題点を挙げて", "書き直すとしたら、どこを変える？", "書き直したほうがいいと思う？", "もう一回言うと、主人公は誰？", "最初から読むと何分かかる？", "どうして最初の話に戻したの？"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "-"}});
        for (const char* q : {"もう一回", "もう一度お願いします"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {"東京の天気は？", "-"}, {q, "-"}});  // it means the question before
        for (const char* q : {"もう一回", "違う話にして", "書き直してもらえる？"}) talk({{"東京の人口は？", "-"}, {q, "-"}});
        for (const char* q : {"タイトルを変えてもらえる？", "最後の場面を書き直してくれませんか？"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "amends"}});
        for (const char* q : {"もっと設定を守って書き直して", "もっと面白く書き直して", "人を増やして最初から書き直して"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "anew"}});
        {   // what a real model wrote: each line in its place, and the same lines slid by one
            const std::vector<std::string> was = {"「灯台、また暗いよ、ゲンさん」", "「うるさい。電球が古ぇだけだ。金なら出せんだ」", "「今月の給料は、もう半分飛んでます」", "「フン。若ぇのが心配するもんだな」", "「ゲンさん、それ……奥さんの薬の金でしょう」", "「明日の朝には直ってやんからな。……寒いから、上におれ」", "「ゲンさん、礼儀正しく言うとるんです、ありがとう」", "「……寒ぇだ、早く」"},
                now = {"「ゲンさん、灯台の明かりがまた暗いです。お疲れさまです」", "「うるさいべらぼう。電球が古かっただけだ。金を出すからいいだろう」", "「今月の給料は、もう半分飛んでしまいました」", "「フン。あんたが心配することだ」", "「ゲンさん、それ……奥さんの薬の金ではないですか」", "「明日の朝には直してやる。……寒いから、上に来い」", "「ゲンさん、礼儀正しく言ってくれて、ありがとうございます」", "「……寒いぞ、早く」"};
            std::string tale, good, slid, old_slid, part; for (size_t i = 0; i < was.size(); i++) { const std::string n = std::to_string(i + 1) + ". "; tale += "海が鳴った。\n\n" + was[i] + "\n\n"; good += n + now[i] + "\n"; slid += n + now[std::min(i + 1, was.size() - 1)] + "\n"; old_slid += n + was[std::min(i + 1, was.size() - 1)] + "\n"; part += n + now[i < 4 ? i : std::min(i + 1, was.size() - 1)] + "\n"; }
            check(std::to_string(renewed(respoken(tale, good))), "1", "new speech in its place"); check(std::to_string(renewed(respoken(tale, slid))), "0", "slid by one, and new"); check(std::to_string(renewed(respoken(tale, old_slid))), "0", "slid by one, and old"); check(std::to_string(renewed(respoken(tale, part))), "0", "slid from the fifth on");
            check(std::to_string(renewed(respoken(tale, "1. リナ「灯台、また暗いですね、ゲンさん」\n1. ゲン「灯台、また暗いぞ、ゲンさん」\n"))), "0", "said by two");
            const std::vector<std::string> tofu = {"「豆腐屋の音吉さん、弟子に入れてください！」", "「なんだ、そりゃ。豆腐屋に女中か」", "「板押しも、木戸開けも、全部やります。飯は食って、金は要りません」", "「甘いことは嫌いだ。うちに来た連中、皆『覚悟は』とか言いやがる。覚悟なんざ、金より高くつくんだ」", "「覚悟より、朝が早ければいいと思います」", "「……豆は誰が茹でる。火加減は誰が見る。夜、板をどう干すか、お前が言うのか」", "「板押し、三年やります。その間に覚えます」", "「……朝は四時だ。四時起きられんなら帰れ」", "「起きます」", "「金も要らぬとは言うが、出せ。月給は三歩目からだ。その分、板は厳しゅうするからな」", "「出します」", "「豆は昨日の分だ。茹でてから、お前の番だ」"};
            std::string shop; for (auto& x : tofu) shop += "湯気が立った。\n\n" + x + "\n\n";
            check(std::to_string(renewed(respoken(shop, "2. 「板押しも、木戸開けも、全部やるってんだ。飯は食って、金は取らねえってんだ」\n3. 「甘えごころは嫌いだ。うちに来た連中、皆『覚悟は』とか言いやがる」\n4. 「……豆は誰が茹でる。火加減は誰が見る。夜、板をどう干すか、てめえが言うのか」\n5. 「……朝は四時だ。四時起きられねえなら帰れ」\n6. 「金も要らねえとは言うが、出せ。月給は三歩目からだ」\n7. 「豆は昨日の分だ。茹でてから、てめえの番だ」\n8. 「豆は昨日の分だ。茹でてから、てめえの番だ」\n"))), "0", "slid and changed a little");
            check(std::to_string(renewed(respoken(shop, "2. 「なんだ、そいつは。豆腐屋に女中か」\n4. 「甘ぇこと嫌いだ。うちに来た連中、皆『覚悟は』とか言いやがる」\n6. 「……豆は誰が茹でる。火加減は誰が見る。夜、板をどう干すか、てめえが言うのか」\n12. 「豆は昨日の分だ。茹でてから、てめえの番だ」\n"))), "1", "only one of them speaks anew");
            check(std::to_string(same_story(tale, respoken(tale, good).text)), "1", "another version"); check(std::to_string(same_story(tale, "リナは十七歳です。ゲンは「……寒ぇだ、早く」と言っていました。")), "0", "an answer about it"); }
        for (const char* q : {"続きを書いて", "続きを書いて、ノートにも書き足して", "続きを200字くらいで書いてノートに足して"}) { const StoryTalk t = story_talk({"灯台の物語を書いて、ノートに保存して"}, q); check(std::to_string(t.writes) + std::to_string(t.anew), "10", std::string("goes on with the story, whatever is kept of it: ") + q); }
        for (const auto& [q, is] : {std::pair{"「守り人」を書き直して", true}, {"「守り人」の年齢を三十歳に変えて", true}, {"「灯台の話」を書き直して", false}, {"最初から書き直して", false}, {"物語を書き直して「守り人」に合わせて", false}}) { const StoryTalk t = story_talk({"灯台の物語を書いて"}, q, {"守り人"}); check(std::to_string(t.aside) + std::to_string(t.writes), is ? "10" : "01", std::string("a note by its title: ") + q); }
        for (const char* q : {"最後はハッピーエンドにして", "ハッピーエンドにして"}) { const auto t = story_talk({"灯台の見張り番の短い物語を書いて。"}, q); check(std::to_string(t.writes) + std::to_string(t.amends), "11", std::string("only its end: ") + q); }
        for (const char* q : {"買い物リストを書き直して", "持ち物リストを最初から書き直して", "買い物リストの牛乳を豆乳に変えて", "日記を書き直して", "「灯台の人物」を書き直して", "「灯台の人たち」をもう一度書き直して", "あらすじを書き直して", "掃除の予定を月曜から火曜に変えて", "日記に今日の天気を書き足して", "買い物リストに牛乳を書き加えて", "献立を作り直して"}) { const StoryTalk t = story_talk({"灯台の物語を書いて"}, q); check(std::to_string(t.anew || t.amends || t.writes), "0", std::string("beside the story: ") + q); }
        for (const char* q : {"書き直して", "最初から書き直して", "その話を書き直して", "灯台の話を書き直して", "「灯台の話」を書き直して", "登場人物を増やして書き直して", "人物の名前を変えて書き直して", "主人公の名前を凪に変えて", "結末を直して", "物語に日記の場面を足して書き直して"}) { const StoryTalk t = story_talk({"灯台の物語を書いて"}, q); check(std::to_string(t.anew || t.amends), "1", std::string("about the story: ") + q); }
        for (const char* q : {"買い物リストを書き直して", "日記を書き直して", "日記に今日の天気を書き足して", "買い物リストに牛乳を書き加えて", "日記の最後の行を消して", "この文を日記の終わりに書いて: 今日は晴れ", "「灯台の人物」を書き直して", "登場人物を書き直して", "登場人物を最初から書き直して", "あらすじを書き直して", "登場人物の一覧を作り直して", "献立を作り直して"}) { const auto t = story_talk({"灯台の見張り番の短い物語を書いて。"}, q); check(t.anew || t.amends || t.writes ? "story" : "aside", "aside", std::string("not the story itself: ") + q); }
        for (const char* q : {"書き直して", "物語を書き直して", "最初から書き直して", "登場人物を増やして書き直して", "登場人物を二人に減らして", "登場人物を三人にして書き直して", "登場人物を変えて書き直して", "人物を全部変えて", "日記を見つける場面を書いて", "主人公が日記を書く場面を足して", "登場人物の口調を直して", "登場人物の名前を変えて", "主人公が日記を書いている話に書き直して", "あらすじに合わせて物語を書き直して", "設定を直して", "続きを書いて"}) { const auto t = story_talk({"灯台の見張り番の短い物語を書いて。"}, q); check(t.anew || t.amends || t.writes ? "story" : "aside", "story", std::string("the story itself: ") + q); }
        for (const char* q : {"見張り番の兄の名前はハヤテにする。ハヤテは三年前に海で行方不明になった。これを入れて続きを書いて", "主人公の名前をナギトに変えて続きを書いて", "見張り番は実は医者にして、続きを書いて"}) check(std::to_string(story_talk({"灯台の見張り番の短い物語を書いて。"}, q).further), "1", std::string("goes on with a change: ") + q);
        for (const char* q : {"続きを書いて", "続けて", "続きを書いて。配達員がその手紙を盗みに来る", "続き。二人が灯台まで配達員を追いかける。見張り番のしゃべり方に気をつけて", "嵐のあとに二人が会う場面を書いて", "見張り番を中心にして続きを書いて", "続きを書いて。最後は悲しい結末にして", "続きを関西弁にして書いて"}) check(std::to_string(story_talk({"灯台の見張り番の短い物語を書いて。"}, q).further), "0", std::string("only goes on: ") + q);
        for (const char* q : {"続き。ガンジが郵便局で一人、鐘を磨いている場面。会話なしで短く", "主人公の名前をナギトに変えて、ガンジの場面のあとに、手紙を読む場面を書いて"}) check(std::to_string(story_talk({"灯台の見張り番の短い物語を書いて。", "見張り番は耳がいいんだっけ？"}, q).writes), "1", std::string("a story also after a question: ") + q);
        for (const char* q : {"書き直して", "もっと短くして", "猫の物語を書いて", "主人公の名前は？"}) check(std::to_string(story_talk({"灯台の見張り番の短い物語を書いて。"}, q).further), "0", std::string("does not go on: ") + q);
        {   const std::string tale = "老人は振り向いた。\n\n「何しに来た」\n\n娘は「弟子に、してください」と言い、「豆腐屋」の暖簾を見た。\n";
            check(std::to_string(spoken(tale).size()), "3", "the lines of speech"); check(respoken(tale, "1. 「何しに来やがった」\n２． 娘：「弟子にしておくんなさい」\n9. 「無い」\n話は以上です").text, "老人は振り向いた。\n\n「何しに来やがった」\n\n娘は「弟子にしておくんなさい」と言い、「豆腐屋」の暖簾を見た。\n", "others in their places"); check(to_respeak(tale), "1. (老人は振り向いた。) 「何しに来た」\n2. (娘は) 「弟子に、してください」\n3. (と言い、) 「豆腐屋」\n", "with the narration before them"); check(respoken(tale, "1. (老人は振り向いた。) 「何の用でえ」").text.find("「何の用でえ」\n\n娘は「弟子に、") != std::string::npos ? "1" : "0", "1", "the narration given back does no harm"); check(respoken(tale, "1. 「何の用でえ」\n2. 「弟子に", false).text, "老人は振り向いた。\n\n「何の用でえ」\n\n娘は", "as far as whole lines reach"); check(respoken(tale, "1. 「何", false).text, "", "nothing before the first"); { const auto x = respoken(tale, "1. 「何しに来た」\n2. 「弟子に、してください」\n3. 「豆腐屋」\n1. 「何の用でえ」\n1. 「何しに来た」\n"); check(std::to_string(x.given) + std::to_string(x.changed) + std::to_string(renewed(x)) + std::to_string(x.text.find("「何の用でえ」") != x.text.npos), "3111", "the last new one of a number counts"); } check(respoken(tale, "老人 = わし / お前 / 〜じゃ\n1. 老人「何しに来た」→「何しに来おった」\n2. 「弟子に、してください」").text, "老人は振り向いた。\n\n「何しに来おった」\n\n娘は「弟子に、してください」と言い、「豆腐屋」の暖簾を見た。\n", "the new one of two"); { const auto x = respoken(tale, "1. 「何の用でえ」\n2. 「弟子に、してください」"); check(std::to_string(x.given) + std::to_string(x.changed) + std::to_string(x.whole), "210", "how many are new"); } check(respoken(tale, "老人は「帰れ」と言った。").text, "", "none with a number");
            check(std::to_string(spoken("「開いたまま\n\n「閉じる」").size()), "1", "one that never ends"); check(spoken("「彼は「行く」と言った」").at(0), "「彼は「行く」と言った」", "one within another"); }
        for (const char* q : {"口調がおかしい", "口調だけ直して", "見張り番の口調だけおかしい。直して", "口調が違う。直して", "口調を直して", "見張り番の話し方が変だ", "一人称が違う", "語尾がおかしい。修正して", "主人の口調がおかしい。もっと江戸っ子らしく", "呼び方が違う"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, kLinesAlone || !std::strstr(q, "もっと") ? "manner" : "blames"}, {"書き直して", "anew"}});
        for (const char* q : {"見張り番の兄の名前はハヤテにする。これを入れて続きを書いて", "名前をナギトに変えて、嵐のあとに二人が会う場面を書いて", "もっと短くして続けて", "少女の名前を変えて、次の章を書いて"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "writes"}});
        for (const char* q : {"口調がおかしい。書き直して", "口調も筋もおかしい", "口調がおかしい。最初から書いて", "口調も設定もめちゃくちゃだ"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "blames"}});
        for (const char* q : {"最後の場面が意味不明。そこだけ直して", "もっと短く書き直して"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "amends"}});
        for (const char* q : {"仕事の話だけど、上司の話がおかしい", "この文章の感想を書いて", "主人公の名前は？", "タイトルの意味を教えて", "このコードの誤字を直して"}) talk({{"灯台の見張り番の短い物語を書いて。", "writes"}, {q, "-"}});
        for (const char* q : {"やっぱり前の版に戻して", "前の版に戻してください。", "一つ前のバージョンがいい", "さっきの話に戻して！", "Go back to the previous version", "没にした版を見せて"}) check(std::to_string(int(goes_back(q))), "1", std::string("the version before: ") + q);
        for (const char* q : {"最初の版に戻して", "Restore the first version, please"}) check(std::to_string(int(goes_back(q))), q[0] == 'R' ? "0" : "2", std::string("the first one, and nothing else: ") + q);
        for (const char* q : {"前の版に戻して、結末だけ変えて", "前の版は何文字？", "前の版と比べて", "前の版をノートに保存して", "前の話の続きを書いて", "書き直して"}) check(std::to_string(int(goes_back(q))), "0", std::string("something else: ") + q);
        check(std::to_string(story_talk({"物語を書いて", "書き直して"}, "やっぱり前の版に戻して").back && !story_talk({"物語を書いて"}, "前の版はおかしい。書き直して").back && !story_talk({"物語を書いて"}, "続きを書いて").back && !story_talk({}, "前の版に戻して").back), "1", "a rejected version is wanted once more");
        talk({{"設定をまとめてから物語を書いて", "-"}, {"書き直せ", "anew"}});
        for (const char* q : {"登場人物を一人ずつ詳しく、全部で600字くらいで「人物」というノートにして", "あらすじをノートに保存して", "旅行の持ち物リストをノートに作って", "今の物語をノートに保存して"}) check(std::to_string(story_talk({"灯台の物語を書いて"}, q).writes), "0", std::string("no version of the story: ") + q);
        for (const char* q : {"灯台の短い物語を300字くらいで書いて。物語はノートに保存して", "灯台の物語を約２０００字以内で書いて、ノートに入れて"}) talk({{q, "writes"}, {"最初から書き直して", "anew"}});
    }
    for (const char* q : {"続きを書いて", "炭治郎が出てくる物語を書いて", "Write a story"}) check(std::to_string(gathers(q)), "0", std::string("only the story: ") + q);

    const std::pair<const char*, const char*> pages[] = {{"https://example.com/page の価格は？", "https://example.com/page"}, {"https://example.com/pageを要約して", "https://example.com/page"}, {"見て(https://a.example/x)。", "https://a.example/x"}, {"Read https://a.example/x_(y).", "https://a.example/x_(y)"}, {"https://a.example/ と https://a.example/", "https://a.example/"},
        {"https://a.example/ と https://b.example/", ""}, {"https://ja.example/wiki/鬼滅の刃 を要約", ""}, {"http://localhost:8080/x が動かない", ""}, {"http://192.168.0.1/ を開く", ""}, {"fetch(\"https://a.example/x\")", ""}, {"https://user:pw@a.example/", ""}, {"httpとは", ""}, {"https://", ""}};
    for (auto& [q, page] : pages) check(address(q), page, std::string("address: ") + q);

    struct Case { const char *what, *question, *goal; std::vector<std::string> lines; const char *of, *rest; };
    const char* const work = "葬送のフリーレンのフリーレン、フェルン、シュタルクの性格と口調を教えて", * const four = "胡蝶しのぶ、冨岡義勇、竈門炭治郎と不死川実弥について調べて";
    for (const Case& c : std::vector<Case>{
        {"a line for each, with a title that holds a name", work, "『葬送のフリーレン』のフリーレン、フェルン、シュタルクの性格と口調", {"葬送のフリーレン フリーレン 性格 口調", "葬送のフリーレン フェルン 性格 口調", "葬送のフリーレン シュタルク 性格 口調", "葬送のフリーレン 公式 キャラクター"}, "葬送のフリーレン フリーレン 性格 口調; 葬送のフリーレン フェルン 性格 口調; 葬送のフリーレン シュタルク 性格 口調", "葬送のフリーレン 公式 キャラクター"},
        {"the same if only the model names the work", "フリーレン、フェルン、シュタルクの性格", "登場人物の性格", {"葬送のフリーレン フリーレン 性格", "葬送のフリーレン フェルン 性格", "葬送のフリーレン シュタルク 性格"}, "葬送のフリーレン フリーレン 性格; 葬送のフリーレン フェルン 性格; 葬送のフリーレン シュタルク 性格", ""},
        {"who has no line gets the goal without the others", four, "鬼滅の刃の胡蝶しのぶ、冨岡義勇、竈門炭治郎と不死川実弥の性格と口調を調べる", {"胡蝶しのぶ 冨岡義勇 鬼滅の刃 性格", "鬼滅の刃 竈門炭治郎 性格"}, "胡蝶しのぶ 鬼滅の刃 性格と口調; 冨岡義勇 鬼滅の刃 性格と口調; 鬼滅の刃 竈門炭治郎 性格; 不死川実弥 鬼滅の刃 性格と口調", ""},
        {"a line that lacks what the goal says gets it", four, "鬼滅の刃 胡蝶しのぶ、冨岡義勇、竈門炭治郎、不死川実弥 公式設定", {"胡蝶しのぶ", "冨岡義勇 水柱", "竈門炭治郎 公式設定", "不死川実弥"}, "鬼滅の刃 公式設定 胡蝶しのぶ; 鬼滅の刃 公式設定 冨岡義勇 水柱; 竈門炭治郎 公式設定; 鬼滅の刃 公式設定 不死川実弥", ""},
        {"whom the model did not name gets nothing", four, "登場人物の設定", {"胡蝶しのぶ 設定", "Giyu Tomioka personality", "竈門炭治郎と不死川実弥 口調"}, "胡蝶しのぶ 設定; ; 竈門炭治郎 口調; 不死川実弥 口調", "Giyu Tomioka personality"},
        {"lines without a name are his whom the goal names", four, "冨岡義勇の性格", {"鬼滅の刃 水柱 口調"}, "; 冨岡義勇の性格|鬼滅の刃 水柱 口調; ; ", ""},
        {"a line about several says nothing twice", work, "登場人物の設定", {"葬送のフリーレン フェルン 性格 口調 葬送のフリーレン シュタルク 性格 口調 葬送のフリーレン 性格"}, "; フェルン 葬送のフリーレン 性格 口調; シュタルク 葬送のフリーレン 性格 口調", ""},
        {"nobody is named", four, "Demon Slayer", {"Shinobu Kocho"}, "; ; ; ", "Shinobu Kocho"},
        {"names in Latin letters", "Compare Java, JavaScript and Rust", "Java, JavaScript and Rust speed", {"JavaScript speed", "java speed"}, "java speed; JavaScript speed; Rust speed", ""}}) {
        const Shares s = share_out(listed(c.question), c.goal, c.lines); std::string is; for (size_t i = 0; i < s.of.size(); i++) is += (i ? "; " : "") + join(s.of[i]); check(is, c.of, c.what); check(join(s.rest), c.rest, "  and the rest");
        std::string written = c.goal; for (auto& l : c.lines) written += "\n" + l;
        bool own = true; for (auto& l : s.of) for (auto& x : l) { std::stringstream w(x); for (std::string y; w >> y;) own = own && written.find(y) != std::string::npos; } check(std::to_string(own), "1", "  every word is the model's");
    }
    // Each line about another person, though not marked
    const auto by = [&](const std::vector<std::string>& l) { std::string r; for (auto& x : names_in_lines(l)) r += (r.empty() ? "" : "|") + (x.empty() ? "-" : x); return r; };
    check(by({"走れメロス メロス 口調 一人称", "走れメロス ディオニス 性格 過去", "走れメロス セリヌンティウス 性格"}), "メロス|ディオニス|セリヌンティウス", "a line for each person");
    check(by({"走れメロス メロス 口調 一人称", "走れメロス ディオニス 性格 過去", "走れメロス 登場人物 一覧 性格"}), "メロス|ディオニス|-", "and one about all of them");
    check(by({"鬼滅の刃 禰豆子 性格", "鬼滅の刃 しのぶ 性格", "鬼滅の刃 善逸 性格"}), "禰豆子|しのぶ|善逸", "a name without kanji");
    check(by({"走れメロス 作品 概要 世界観", "走れメロス 登場人物 口調 性格", "走れメロス 王 政治 時代"}), "", "no names in what is asked about the work");
    check(by({"童磨 プロフィール 身長 体重 鬼滅の刃", "鬼滅の刃 上弦 童磨 身体能力 身長"}), "", "nor where all lines are about one person");
    check(by({"京都市 もみじ 見頃 2026", "Kyoto autumn leaves peak dates"}), "", "nor in other searches"); check(by({"東京 人口 2026 統計", "東京 面積 統計 公式"}), "", "nor where only what is asked differs");
    // How long a story shall be, and whether it has people with a manner of their own
    for (auto& [s, n] : std::vector<std::pair<std::string, int>>{{"3000字から4000字くらいでお願いします", 3500}, {"文字数は3000〜4000字。", 3500}, {"分量は3000字以上4000字以内", 3500}, {"2,000字で書いて", 2000}, {"about 600 words", 3000}, {"1889年、名字は二字", 0}}) check(std::to_string(letters_wanted(s)), std::to_string(n), "the length of: " + s);
    for (auto& [s, n] : std::vector<std::pair<std::string, int>>{{"鳴った。\n\n（了）\n", 14}, {"It rang.\nThe End", 9}, {"鳴った。\n「了解」\n", -1}, {"鳴った。\n終わりだ。", -1}, {"", -1}}) check(std::to_string((int)end_mark(s)), std::to_string(n), "a mark of the end: " + s);
    for (auto& [s, n] : std::vector<std::pair<std::string, std::string>>{{"・ナギサの一人称「わたし」で、最初から最後まで。", "わたし"}, {"「俺」の視点で書いて", "俺"}, {"イツキ 一人称は「僕」。丁寧に話す", ""}}) check(teller_of(s), n, "who tells it: " + s);
    check(secrets_of("- 年齢：24歳\n- 秘密：証文のことは、廉太と志乃しか知らない。\n- 口調：短い\n", 600), "秘密：証文のことは、廉太と志乃しか知らない。", "who knows what");
    { const std::string x = "「若、この金の行き先だけは承服できませぬ」\n"; check(std::to_string(comes_back(x + "雪。\n" + x + "風。\n", 0) == std::string::npos) + std::to_string((int)comes_back(x + "雪。\n" + x + x, 0) == int(2 * x.size() + std::strlen("雪。\n"))), "11", "a line that comes a third time"); }
    check(std::to_string(outlined(std::string(900, 'x') + "＜話の運び＞\n1 日没")) + std::to_string(outlined("あらすじを書いて")), "10", "what is to happen is laid down");
    for (auto& [s, n] : std::vector<std::pair<std::string, int>>{{"鳴った。\nこの物語は、すでに最後の一文で終わっています。\n", 13}, {"鳴った。\nただ、一つ直したい所がある。", 13}, {"鳴った。\n——訂正。指示どおり、その先は書かない。", 13}, {"鳴った。\nその後の説明は、この物語にはありません。", 13}, {"鳴った。\n「この物語は、ここで終わりだ」", -1}, {"鳴った。\nこの話はもう誰にもしないと決めた。", -1}, {"鳴った。\n以前の俺なら笑っただろう。", -1}, {"鳴った。\n本文の紙は白かった。", -1}}) check(std::to_string((int)remark(s)), std::to_string(n), "a remark about the story: " + s);
    {   // A line of the plan or of a sheet never comes to be seen, in whatever pieces it is written
        const std::string tale = "蔓が鳴った。\n「2人で行こう」\n10人が見ていた。\n3.5メートルの枝だ。\n場面を思い出した。\n「場面2の台詞だ」と笑った。\n"; const std::vector<std::string> noted{"1.アオトが煙に気づく", "2.道に迷ってユラと出会う", "クサビの家の戸口、昼前"};
        const std::string mixed = "2.道に迷ってユラと出会う。場面2の\n蔓が鳴った。\n「2人で行こう」\n10人が見ていた。\n／場所と時刻：昼\n3.5メートルの枝だ。\n場面を思い出した。\nクサビの家の戸口、昼前。\n「場面2の台詞だ」と笑った。\n3。ユラが笑う\n場面3";
        for (size_t by : {1, 2, 3, 7, 50, 1000}) { std::string shown, rest; for (size_t i = 0, k; i < mixed.size(); i = k) { k = std::min(mixed.size(), i + by); while (k < mixed.size() && (mixed[k] & 0xC0) == 0x80) k++; shown += without_plan(std::exchange(rest, "") + mixed.substr(i, k - i), shown.empty() || shown.ends_with('\n'), noted, k == mixed.size(), rest); } check(shown + rest, tale, "no line of the plan, in pieces of " + std::to_string(by)); }
        for (size_t by : {1, 4, 1000}) {  // told to go on, it begins with the last lines once more
            const std::string late = " 少女は扉を閉めて歩き出した。\n\n「はい」\n\n鐘が鳴った。\n「はい」\n"; std::vector<std::string> again = last_lines("雪だった。\n\n少女は扉を閉めて歩き出した。\n\n「はい」\n", 0); std::string shown, rest;
            for (size_t i = 0, k; i < late.size(); i = k) { k = std::min(late.size(), i + by); while (k < late.size() && (late[k] & 0xC0) == 0x80) k++; shown += without_plan(std::exchange(rest, "") + late.substr(i, k - i), shown.empty() || shown.ends_with('\n'), {}, k == late.size(), rest, &again); }
            check(shown + rest, "鐘が鳴った。\n「はい」\n", "what stood before the call to go on comes once, in pieces of " + std::to_string(by));
        }
        for (size_t by : {3, 9, 1000}) { const std::string dot = "「要りません」\n。老人は小銭を引っ込めた。\n\n、そして雨。\n"; std::string shown, rest; for (size_t i = 0; i < dot.size();) { size_t k = std::min(dot.size(), i + by); while (k < dot.size() && (dot[k] & 0xC0) == 0x80) k++; shown += without_plan(std::exchange(rest, "") + dot.substr(i, k - i), shown.empty() || shown.ends_with('\n'), {}, k == dot.size(), rest); i = k; } check(shown + rest, "「要りません」\n老人は小銭を引っ込めた。\n\nそして雨。\n", "no line begins with the end of a sentence"); }
        { std::string rest; check(without_plan("「「少女は、…」から続き。」\n「昨日の続きだ」\n", true, {}, true, rest), "「昨日の続きだ」\n", "a line that says where it goes on"); }
        check(std::to_string(outlined(std::string(900, 'x') + "\n■流れ\n朝")), "1", "a heading is enough for an outline");
    }
    check(std::to_string(letters_in("霧は、 a\n　b")), "5", "letters without spaces");
    check(std::to_string(lays_people("瀬名 一人称は「俺」\n小夜 口調は丁寧")) + std::to_string(lays_people("一人称は「俺」の物語を書いて")), "10", "two people or more");
    return bad != 0;
}
