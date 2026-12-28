#include "script.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

#include "tokenizer.h"

namespace mk {
namespace {
// Han characters from U+4E00 on that Japanese is written with, one bit each: those of its encodings (code page 932 and the common-use
// list) without the forms that today only Chinese uses, like 个 or 增. Old forms that live on in names and stories are in, like 國 or 龍.
const uint64_t kJapaneseHan[328] = {
    0x9b46214243f36f8b, 0x400a0004e3e0e82c, 0x04497977db365f61, 0x1845603ae3f0acd7, 0x375180003403e60b, 0x986982007eebe0c8, 0x8060e8032d56ad08, 0xc568c03aad93661c,
    0x02403f7ec654aa60, 0x21751020146183cd, 0x40b4300007122021, 0x083060a80562a624, 0x9c84040285740017, 0x11e27d3414117ffb, 0x60d71f7122efb665, 0x676316c338403870,
    0x0fc946b020b24dd9, 0xa03f86386850bc98, 0x5232be4998140388, 0xc60400ddaba422ab, 0x8f0a841b26e1a1e6, 0x89bfc241559e27ea, 0x084d236185480010, 0x05cfff3eaad07f0c,
    0x7b406a41a803ff18, 0x38eb050080024744, 0x710c9b3410055c51, 0xa404632601000397, 0x430ac000005180d0, 0x5800000830c89071, 0x00411f80f7000ed9, 0x62800018941000b0,
    0x0156820001d00240, 0x05101d1008015004, 0x10404025001084c1, 0xa60d40094c88410f, 0x098121c0900c8b19, 0x800006720203c485, 0x0009141d00080b04, 0x16900009905c49c9,
    0x2433841222200c65, 0x42250a0647960c03, 0x4f0c090090880028, 0x3c87582092a214a2, 0x41867ea41f618e04, 0x2118572d2dbbc390, 0x4e0411382a48241e, 0x88400d60161b0a40,
    0x106082218502020a, 0x8000144404000243, 0x700000000c040000, 0x0c00024a00c11a06, 0x4045140400401a00, 0x042b0878bdf30021, 0x8379407cbfa0bba1, 0xc56953b6e91d12fd,
    0xff022115444ace76, 0x0242c033402bed23, 0x5dca1b4200131000, 0x0c61a703020000a0, 0x000002848ff24880, 0x0048b200100d5804, 0x3780500420011894, 0x68be49ea684d3200,
    0x21c9a8202e42184c, 0x7f3c001e80b050b9, 0x01e028c114e0849a, 0xddd3130bac49870e, 0x51b2a2e289fbbe1a, 0x928b3ec632ca5422, 0x32986703438f1cbf, 0xa923081173c03028,
    0x04028fe33a458000, 0x00a1bf3da6252c4e, 0x317c06c98cd43e1a, 0x0edf0189d52a00e0, 0xe09111838c22e34b, 0x40fbc9aca6287d94, 0x44445a9007534484, 0xf554004800013dc8,
    0x891cc442ec5f7701, 0x9242410949282b83, 0x3a22184059fe061d, 0xc0eaf0033b9fb7e4, 0xa400898082021382, 0x0cc44b8010a1b200, 0x48341faf8944d309, 0x0470420a0c458259,
    0x4450314010c8a040, 0x0540828101004004, 0x1a056a30642c0108, 0x6046904f01046026, 0xcbf09c1811000021, 0x00b5104c63c28120, 0x3201b8b29a83538c, 0x0c0233e70a84987a,
    0x9872e1b1d038d6cd, 0x0459c3f4c2848a1e, 0xd314484523c2439a, 0xffbd024136400292, 0xa5d27dc0e8f0eb01, 0xd0afa47fd24bc242, 0x0bd8824734a11aa0, 0xc83ad294651bc453,
    0x33140e0640c8001e, 0xc0d00088b21f615f, 0x166ba1c5a898a02a, 0x0604c00b85b4af50, 0xa251056e1e04f933, 0x73b8ed0776380400, 0xc816408119324406, 0xaa04298463097c8a,
    0x27614e068a941c20, 0xc10c0046830009d0, 0x0908540910816011, 0x0c000514cc0a000e, 0x6784008ba0440030, 0x8a18865c8a185288, 0x8cbe8c1040602e59, 0x00089800895c6821,
    0xc1900010089a8100, 0x640d8505f4a14007, 0xff0a48060e49314e, 0x000b852e2ea81632, 0x696c0e20ca841810, 0x0390d65816000032, 0x112490001a6851a0, 0x1aae5c52432698e1,
    0x5700fafbae280fa0, 0xc044c88099406408, 0xa4c48424b1419005, 0x41941000603a1a34, 0xc106180d003a8246, 0x1511e05091100022, 0x022a041a00824155, 0x446ad8138910004f,
    0x400511c0ed228aa2, 0x3101880001021000, 0x0f08f80002044620, 0x22020000a2008900, 0x1040004216108210, 0x200052f4126052c0, 0x4202110082308510, 0xda2070e100b5430a,
    0xfc61150008002040, 0x62140286ab0419c1, 0x4246900500440087, 0x318032070a85405c, 0xc0d0ce30b8c00400, 0x048504080080c030, 0x280c020000400a90, 0x4122642940446705,
    0x847c4664000002e8, 0x4049861dde200002, 0x20010084c0000a08, 0x01c742c510108400, 0x1d8f9968d52a7038, 0x8199a6f53e12be50, 0x732e08282412cac4, 0xd41d020c4b3424ac,
    0x0811009780002a02, 0x6d451784114411c4, 0x879140405e4949dd, 0x49144438c8c4254c, 0x15800271c8001b92, 0xc200096a0c0000c1, 0xba49302140024800, 0x1008e2ac1c802080,
    0x841400e300341004, 0x1414981020004020, 0x5420868804aa70c2, 0x2010918004130c62, 0x54011c4002064082, 0x04802125e4c90383, 0xe60900c02810e433, 0x080112da81260a03,
    0xf884400197906901, 0xa6510a0e0081e24d, 0x8441c60081ec011a, 0x8741acefb62ea9b8, 0x026811614b028d54, 0x043350a02057bb60, 0x01122402f7b4a8c0, 0x00c8227120009ad3,
    0xe1800c8a809e2081, 0x402810318151b009, 0x620e69b689a52a0e, 0x4d548085d1444425, 0x862dd8071fb12c75, 0x226a414e5841d97c, 0xedb7f80c9e088200, 0x0814931375268c80,
    0x4ea44846c8040e32, 0xaa0120c066742c4a, 0x00000000181dc70c, 0x0000000000000000, 0x0540000000000000, 0x03a54f81813370a0, 0x2344c312641055ec, 0x1a090a4300341462,
    0xa848010213a5187b, 0xe2d88106c5440440, 0x0416b6262d481ad0, 0x311280326e405058, 0x420a82080c0007e4, 0x87134860803b4840, 0xc52903193428850d, 0x581825a9070a2345,
    0x03e85e00d9c573a6, 0x41c6cd54a7000081, 0x2b0ab860a2042800, 0x0e1a08eada9e0020, 0x0376890811c0427e, 0x98a8000401058621, 0x20220d05c44846a0, 0x28d78a01914854a2,
    0x3122160500087898, 0x06a2fa4e08804340, 0x9b14200292110814, 0x9010500016432e52, 0x2020304285ba0041, 0x40802f0807a84f0b, 0x0601df501a930591, 0x4e8006303021a202,
    0x8001a00404c80cc4, 0x0a020880d4116000, 0x00418e1800281c00, 0x4b00f210ca106ad0, 0x889002201506274d, 0x8150454982a85a00, 0x2c08880480002004, 0x4ac48001000508d1,
    0x0202008e0062e0a0, 0xe0a5090e2a8c3055, 0x80b3481442c42906, 0x733c01029330803e, 0x09400c20700d1494, 0xc094a451c040301a, 0x800c96c205c88dca, 0x001000c834040000,
    0x1cda2428a9cd550d, 0x120f7a4d48370142, 0xd20531fb452a32b4, 0x45ca68d7dc44b894, 0x420819422ed15097, 0xa09718409d48d202, 0x0000000006455008, 0x0000000000000000,
    0x8480000000000000, 0x17001c0604215542, 0xb9d5ff8761107624, 0x3c1124555c0a659f, 0x00000000005dadb0, 0x009b28d000000000, 0x4408010802000422, 0x90288d0a2c409804,
    0x00310400e0018700, 0x1054001982211794, 0x40039c02021a2cb2, 0x7900080c8804bd60, 0xcb088640ba3c1628, 0x0000001e90807074, 0x9c874088d8000000, 0x2791ae6404124034,
    0x5366408fe6fbe86b, 0xb5e0e3ab137feea6, 0x012285480002069f, 0x20a0211608004402, 0x0004208002040004, 0x01ac162c01547e00, 0x0530841410852a84, 0x906060fafdc3f3c3,
    0x9690120040336440, 0x418200d44e834b31, 0x028020801d6a0129, 0x9f0c269102ad8000, 0x0c24d96b67018044, 0x5021500118d02910, 0x0201509004d01000, 0x0100013261c30148,
    0x0542080207190088, 0xf0a104054c0e0122, 0x0000000000000002, 0x0000000000000000, 0x0000000000000000, 0x0080000000000000, 0x5a0421bd035e8e8d, 0x0000002601703488,
    0x8804c50210000000, 0x25ed147cf801b815, 0x1ad580893bb0ed60, 0x0ac50d0c08627af3, 0x6a0d0490524ae5d1, 0x16122b574264a25c, 0x001829491101a872, 0x886c600010080948,
    0x39913012058f916e, 0x001b08a049b07840, 0x0042850000000000, 0x7014aa0498000058, 0x60005193601d1628, 0x0000000000a71a24, 0x1018712043c00000, 0x89066004a9270172,
    0x40010900020cc022, 0x00000e348420600d, 0x1101210000000000, 0x0892ac4cd30a8011, 0x1806c3ac85000040, 0x003480000512e03e, 0x0a126d0180cec008, 0x0027011e08568641,
    0x4e05e032083d3751, 0x01400081048401c0, 0x0000000000000000, 0x00591aa000000000, 0xc8001d48882443c8, 0x0405981372030152, 0x0d148a1004008280, 0x2704a04002088046,
    0x000000004e000000, 0x8320000000000000, 0xcf002640a0ae1902, 0x3ad080213b15f010, 0x4800100300284180, 0x00c414cd8010cc00, 0x0000000130202000, 0x0000000000000000};
}  // namespace

Script script_of(std::string_view s) {
    Script r = Script::NONE;
    for (size_t i = 0; i < s.size();) {
        const unsigned char b = (unsigned char)s[i]; const size_t n = b < 0x80 ? 1 : b < 0xC0 ? 0 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4; if (!n || i + n > s.size()) { i++; continue; }  // part of a character
        uint32_t c = n == 1 ? b : b & (0x7F >> n); for (size_t k = 1; k < n; k++) c = c << 6 | ((unsigned char)s[i + k] & 0x3F);
        i += n; Script x = Script::NONE;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c < 0x250 && c != 0xD7 && c != 0xF7)) x = Script::LATIN;
        else if ((c >= 0x3041 && c <= 0x309F) || (c >= 0x30A1 && c <= 0x30FA) || c == 0x30FC || c == 0x3005 || (c >= 0x4E00 && c < 0xA000 && kJapaneseHan[(c - 0x4E00) / 64] >> (c % 64) & 1)) x = Script::JAPANESE;
        else if ((c >= 0x370 && c < 0x2000) || (c >= 0x3100 && c < 0x3130) || (c >= 0x3400 && c < 0x4DC0) || (c >= 0x4E00 && c < 0xA000) || (c >= 0xAC00 && c < 0xD7B0)) return Script::OTHER;
        if (r == Script::NONE) r = x;
    }
    return r;
}
// Everyday words that have the name of a language, of code or of writing in them, but do not mean it.
static std::string without_everyday(std::string_view text) {
    std::string s(text);
    for (const char* w : {"レコード", "コードレス", "バーコード", "QRコード", "二次元コード", "ドレスコード", "コードネーム", "コード進行", "電源コード", "延長コード", "言い訳", "申し訳", "内訳", "語り", "語る", "語っ", "語ら", "語れ", "語ろ", "字幕", "字数",
                          "会のプログラ", "祭のプログラ", "祭りのプログラ", "式のプログラ", "大会プログラ", "番組プログラ", "研修プログラ", "教育プログラ", "運動プログラ", "減量プログラ"}) for (size_t i = 0; (i = s.find(w, i)) != s.npos;) s.replace(i, std::strlen(w), " ");
    return s;
}
Script script_of_question(std::string_view text) {
    const std::string s = without_everyday(text);
    // Another language or code is asked for: then every script is welcome.
    for (const char* w : {"英語", "英文", "英単語", "中国語", "韓国語", "フランス語", "ドイツ語", "スペイン語", "イタリア語", "ポルトガル語", "ロシア語", "ギリシャ語", "ラテン語", "アラビア語", "タイ語", "ベトナム語", "外国語",
                          "翻訳", "英訳", "和訳", "訳して", "簡体字", "繁体字", "ローマ字", "コード", "プログラ", "関数", "スクリプト", "正規表現", "SQL", "HTML", "Python", "Java", "C++", "```",
                          "ranslat", "Japanese", "Chinese", "Korean", "Russian", "Greek", "Arabic", "Kanji", "kanji", "iragana", "atakana"}) if (s.find(w) != s.npos) return Script::NONE;
    bool latin = false;
    for (size_t i = 0; i < s.size(); i++) {
        const unsigned char a = (unsigned char)s[i], b = i + 1 < s.size() ? (unsigned char)s[i + 1] : 0;
        if (a == 0xE3 && b >= 0x81 && b <= 0x83) return Script::JAPANESE;  // kana
        latin = latin || (a >= 'a' && a <= 'z');
    }
    return latin && script_of(s) == Script::LATIN ? Script::LATIN : Script::NONE;
}
bool only_japanese(std::string_view text) {
    const std::string s = without_everyday(text);
    for (const char* w : {"英語", "英文", "英単語", "英作文", "英会話", "英字", "中国語", "韓国語", "朝鮮語", "外国語", "母国語", "か国語", "カ国語", "ヶ国語", "各国語", "広東語", "北京語", "台湾語", "現地語", "独語", "仏語", "漢語", "原語", "略語", "何語", "言語", "単語", "語学", "語源", "漢文", "中国文",
                          "翻訳", "訳し", "訳す", "訳せ", "訳文", "英訳", "和訳", "邦訳", "全訳", "直訳", "意訳", "通訳", "対訳", "ranslat", "漢字", "体字", "字体", "旧字", "ローマ字", "この字", "字の意味", "字の読", "字の書", "文字化け", "顔文字", "特殊文字", "ハングル", "ピンイン"}) if (s.find(w) != s.npos) return false;
    for (const char* w : {"語", "文字"}) for (size_t i = 0; (i = s.find(w, i)) != s.npos; i++) if (i >= 3) {  // タイ語, キリル文字
        const unsigned char x = s[i - 3], y = s[i - 2], z = s[i - 1]; if (x == 0xE3 && ((y == 0x82 && z >= 0xA1) || (y == 0x83 && z <= 0xBC))) return false;
    }
    if (script_of(s) == Script::OTHER) return false;
    for (size_t i = 0; i < s.size(); i++) if ((unsigned char)s[i] >= 0xE0 && script_of(std::string_view(s).substr(i, 3)) == Script::JAPANESE) return true;
    return false;
}
// Chinese words of signs that Japanese has, too: what no Japanese word has in it.
static bool chinese(std::string_view s) {
    for (size_t i = 0; i < s.size(); i += 3) if ((unsigned char)s[i] < 0xE4) return false;  // not only Chinese characters
    const auto has = [&](std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&](const char* w) { return s.find(w) != s.npos; }); };
    if (has({"是"})) return !has({"是非", "是正", "是認", "是々", "社是", "国是", "党是", "如是", "頑是"});
    if (const size_t i = s.find("也"); i != s.npos && i + 3 < s.size()) return true;  // at the end it is one of a name
    return has({"没有", "可以", "看到", "得到", "知道", "起来", "那里", "管道", "因此", "如果", "如此", "以及", "以后", "之后", "然后", "正在", "一些", "有些", "自己的", "其他的", "就会", "就要", "就能", "就在", "就可", "就不", "就有", "都不", "都在", "都能", "都要", "都有"});
}
void strangers(const Tokenizer& tok, const std::vector<std::pair<float, int>>& top, int k, Script home, std::vector<char>& out, bool latin, const std::unordered_set<int>& own, bool prose) {
    out.assign((size_t)std::max(k, 0), 0); if (home == Script::NONE) return;
    double sum[4] = {}; std::vector<Script> of(k);
    for (int i = 0; i < k; i++) {
        const auto t = tok.bytes(top[i].second); of[i] = prose && chinese(t) ? Script::OTHER : script_of(t); const bool digit = std::any_of(t.begin(), t.end(), [](char c) { return c >= '0' && c <= '9'; });  // a number may want its unit
        sum[(int)(prose && of[i] == Script::NONE && !digit ? home : of[i])] += std::exp(double(top[i].first) - top[0].first);
    }
    for (int i = 0; i < k; i++) out[i] = of[i] != home && of[i] != Script::NONE && (latin || of[i] != Script::LATIN) && sum[(int)of[i]] < (!prose ? kSure : of[i] == Script::LATIN ? kSureProse : kNeverProse) * sum[(int)home] && !own.count(top[i].second);
}

}  // namespace mk
