// What of a new version is decided without network and files: which one is newer, whether it can be taken, and what comes out of its archive.
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

#include "unpack.h"
#include "update.h"

using namespace mk;
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
static std::string bytes(const char* h) { std::string r; for (; *h; h += 2) { const char b[] = {h[0], h[1], 0}; r += (char)std::strtol(b, nullptr, 16); } return r; }
static std::string taken(const std::string& archive, const char* name) { try { return unpack(archive, name); } catch (const std::runtime_error&) { return "thrown"; } }

int main() {
    const auto n = [](const char* s) { return update::numbers(s); }; using N = update::Numbers;
    check(n("1.2.3") == N{1, 2, 3} && n("10.0.0") > n("9.99.99") && n("1.10.0") > n("1.9.9"), "versions are compared by their numbers");
    bool none = true; for (const char* s : {"", "1", "1.2", "1.2.", "1.2.3.4", "1.2.3-beta", "v1.2.3", " 1.2.3", "1..3", "-1.2.3", "12345678.0.0", "f8826b8 (2026-12-26)"}) none = none && !n(s); check(none, "what is no release has none");

    const std::string sum(64, 'a'); const auto one = [&](const std::string& tag, const std::string& more, const std::string& size = "9", const std::string& digest = "sha256:" + std::string(64, 'a')) { return R"({"tag_name":")" + tag + R"(","published_at":"2027-01-02T03:04:05Z","body":"text\r\n\r\n- one\r\n* two\r\nno point","assets":[{"name":"x.zip","size":)" + size + R"(,"digest":")" + digest + R"("}])" + more + "}"; };
    const auto pick = [](const std::string& l, const char* than = "1.0.0") { return update::newest(Json::parse("[" + l + "]"), than, "x.zip"); };
    auto r = pick(one("v1.1.0", "") + "," + one("v1.10.0", "") + "," + one("v1.2.0", "") + "," + one("v0.9.0", ""));
    check(r && r->version == "1.10.0" && r->tag == "v1.10.0" && r->size == 9 && r->sha256 == sum && r->changes.a.size() == 3 && r->changes.a[2].str("version") == "1.1.0", "the newest one, and what all between have changed");
    check(r && r->changes.a[0].str("date") == "2027-01-02" && r->changes.a[0].find("changes")->a.size() == 2 && r->changes.a[0].find("changes")->a[1].s == "two", "with its date and points");
    none = true; for (const std::string& x : {one("v1.0.0", ""), one("v0.9.9", ""), one("v2.0.0", R"(,"draft":true)"), one("v2.0.0", R"(,"prerelease":true)"), one("nightly", ""), one("v2.0.0-beta", ""), one("v2.0.0", "", "0"), one("v2.0.0", "", "9e9"), one("v2.0.0", "", "9", ""), one("v2.0.0", "", "9", "sha1:" + sum), one("v2.0.0", "", "9", "sha256:"), std::string(R"({"tag_name":"v2.0.0","assets":[]})"), std::string("{}"), std::string("5")}) none = none && !pick(x);
    check(none, "not one that is the same, older, a draft, for trying out, or without a file and its checksum"); check(!pick(one("v2.0.0", ""), "f8826b8 (2026-12-26)"), "nothing for a program that is no release");

    std::string two; for (int i = 0; i < 300; i++) two += "two ";
    for (int i = 0; i < 200; i++) two += (char)i;
    const std::string tar = bytes(
        "1f8b08001618306b02ff4bd4cfcf4b65a02d300002331313300d04e834101822b141e2666666060c0a060c7400a5c5258945402b19462630641805231924ea9794"
        "e70f6cfe3732353740cfffe646a6a3f99f1e0018fb0aa378148fe2513c1430032313330b2b1b3b072717370f2f1fbf80a090b088a898b884a494b48cac9cbc82a2"
        "92b28aaa9aba86a696b68eae9ebe81a191b189a999b985a595b58dad9dbd83a393b38bab9bbb87a797b78faf9f7f4060507048685878446454744c6c5c7c426252"
        "724a6a5a7a466656764e6e5e7e4161517149695979456555754d6d5d7d436353734b6b5b7b476757774f6f5fff848993264f993a6dfa8c99b366cf993b6ffe8285"
        "8b162f59ba6cf98a95ab56af59bb6efd868d9b366fd9ba6dfb8e9dbb76efd9bb6fff8183870e1f397aecf868cb63148c8251300a46c1281805a360148c8251300a"
        "46c1281805a360148c8251300a46c1281805a360148c8251406d0000ce83868b00280000"), zip = bytes(
        "504b030414000000000000002100b7efdc83010000000100000005000000612f6f6e6531504b030414000008080000002100a5802976090000004c000000080000"
        "00612fe697a5e69cacaba8a006a8ac024100504b0304140000000800000021004788fb72de0000007805000005000000612f74776f2b29cf572819c5a378148fe2"
        "2180191899985958d9d83938b9b87978f9f8050485844544c5c42524a5a46564e5e4151495945554d5d43534b5b47574f5f40d0c8d8c4d4ccdcc2d2cadac6d6ced"
        "ec1d1c9d9c5d5cdddc3d3cbdbc7d7cfdfc030283824342c3c22322a3a26362e3e2131293925352d3d23332b3b27372f3f20b0a8b8a4b4acbca2b2aabaa6b6aebea"
        "1b1a9b9a5b5adbda3b3abbba7b7afbfa274c9c3479cad469d367cc9c357bcedc79f3172c5cb478c9d265cb57ac5cb57acdda75eb376cdcb479cbd66ddb77ecdcb5"
        "7bcfde7dfb0f1c3c74f8c8d163c701504b0102140314000000000000002100b7efdc830100000001000000050000000000000000000000800100000000612f6f6e"
        "65504b0102140314000008080000002100a5802976090000004c000000080000000000000000000000800124000000612fe697a5e69cac504b0102140314000000"
        "0800000021004788fb72de00000078050000050000000000000000000000800153000000612f74776f504b050600000000030003009c000000540100000000");
    for (const std::string& a : {tar, zip}) {
        check(unpack(a, "a/one") == "1" && unpack(a, "a/two") == two, a[0] == 'P' ? "a file out of a .zip" : "a file out of a .tar.gz"); check(taken(a, "two") == "thrown" && taken(a, "") == "thrown", "only by its whole name");
        for (size_t i = 0; i < a.size(); i++) { taken(a.substr(0, i), "a/two"); for (int f : {1, 0x80, 0xff}) { std::string x = a; x[i] = char(x[i] ^ f); taken(x, "a/two"); } }
        check(true, "damaged ones do no harm"); check(taken(a.substr(0, a.size() / 2), "a/two") == "thrown", "half of one gives nothing");
    }
    check(unpack(zip, "a/日本") == std::string(70, 'x') + "yzyzyz", "a Japanese name"); check(taken("", "x") == "thrown" && taken("hello", "x") == "thrown", "what is no archive");
    return bad != 0;
}
