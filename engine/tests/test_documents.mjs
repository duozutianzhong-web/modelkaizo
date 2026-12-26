// Reads files as the chat page does: node engine/tests/test_documents.mjs. The files in documents/ were written by LibreOffice, openpyxl and python-pptx.
import { readFileSync } from "node:fs"; import { Blob, File } from "node:buffer"; import { deflateRawSync } from "node:zlib"; import { read } from "../../web/documents.js";
globalThis.File ??= File; const here = new URL("documents/", import.meta.url); let bad = 0, n = 0;
const check = (what, got, want) => { n++; if (want instanceof RegExp ? want.test(got) : got === want) return; bad++; console.error(`${what}\n  is   ${JSON.stringify(got)}\n  not  ${want instanceof RegExp ? want : JSON.stringify(want)}`); };
const load = name => readFileSync(new URL(name, here)), open = (name, ...parts) => read(new File(parts, name)), text = async (name, ...parts) => (await open(name, ...parts)).text, fault = (...a) => open(...a).then(r => "read: " + r.text.slice(0, 40), e => e.message);
const hex = s => Uint8Array.from(s.match(/../g), h => parseInt(h, 16));

// --- Documents
const long = "東京の会議室で2026年12月26日に開かれた会議の記録です。出席者は五名で、来年度の予算と、新しい機械の購入について話し合いました。長い段落は折り返されますが、読み取った文では一つの段落のままでなければなりません。", table = "品名 | 数量 | 金額\n旋盤 | 2 | 1,200,000\n合計 |  | 1,200,000";
const note = (x, square) => `# 会議の記録\n${long}\n## 決まったこと\n- 予算は一割増やす\n- 機械は二台買う\n1. 見積もりを取る\n2. 三月までに決める\n\n${table}\n\nEnglish text with bold words, ${square} and “quotes”.\n残る文入れた文[^1]\n\n[^1]: 脚注の文です。`;
check("Word", await text("note.docx", load("note.docx")), note("", "x^2"));
check("OpenDocument", await text("note.odt", load("note.odt")), note("", "x2"));
const pdf = load("note.pdf"), page = await open("note.pdf", pdf);
check("PDF", page.text, `会議の記録\n${long}\n\n決まったこと\n• 予算は一割増やす\n• 機械は二台買う\n\n1.見積もりを取る\n2.三月までに決める\n\n${table}\n\nEnglish text with bold words, x^2 and “quotes”.\n残る文消えた文入れた文1\n\n1脚注の文です。`); check("pages", page.pages, 1);
check("vertical PDF", await text("vertical.pdf", load("vertical.pdf")), "縦に書いた文\n右の行から左の行へ読みます。長い段落は折り返されますが、読み取った文では一つの段落のままでなければなりません。\n「かぎ括弧」や、句読点、長音のデータも正しい向きです。");
// No table of places: the reader has to find the objects itself. Nobody has drawn the values of the form.
check("form and Arabic in a PDF", await text("form.pdf", `%PDF-1.7
1 0 obj <</Type/Catalog/Pages 2 0 R>> endobj 2 0 obj <</Type/Pages/Kids[3 0 R]/Count 1>> endobj
3 0 obj <</Type/Page/Parent 2 0 R/MediaBox[0 0 300 200]/Contents 4 0 R/Resources<</Font<</F 5 0 R/A 6 0 R>>>>/Annots[
<</Subtype/Widget/FT/Tx/V<FEFF5C717530>/Rect[80 148 200 162]>><</Subtype/Widget/FT/Btn/AS/Yes/Rect[20 118 30 128]>><</Subtype/Widget/FT/Btn/AS/Off/Rect[20 98 30 108]>>]>> endobj
4 0 obj <</Length 175>> stream
BT /F 10 Tf 1 0 0 1 20 150 Tm (Name:) Tj 1 0 0 1 34 120 Tm (paid) Tj 1 0 0 1 34 100 Tm (sent) Tj /A 10 Tf 1 0 0 1 20 60 Tm (\\(dcba\\)) Tj ET
endstream endobj 5 0 obj <</Type/Font/Subtype/Type1/BaseFont/Helvetica>> endobj
6 0 obj <</Type/Font/Subtype/Type1/BaseFont/Helvetica/ToUnicode 7 0 R>> endobj 7 0 obj <</Length 99>> stream
1 begincodespacerange <61><64> endcodespacerange 4 beginbfchar <61><0633> <62><0644> <63><0627> <64><0645> endbfchar
endstream endobj trailer <</Root 1 0 R>>`), "Name:  山田\n\n☑ paid\n☐ sent\n\n(سلام)");
check("PowerPoint", await text("slides.pptx", load("slides.pptx")), "[スライド 1]\n# 来年度の計画\n売上を伸ばす\n  - 新しい店を二つ開く\n(ノート) ここで質問を受ける\n\n[スライド 2]\n# 表\n地区 | 売上\n北 | 1,234\n\n[スライド 3]\n(グラフ)\n | 売上\n一月 | 3\n二月 | 4.5\n組の中の文");
const sheet = await text("sheet.xlsx", load("sheet.xlsx")); check("Excel", sheet.split("\n").slice(1, 53).map(l => l.split(" | ")[1] ?? "").join("|"),
  "1,234,568|1,234,567.89|-1,235|-1,235|12.3%|50%|¥1,234|▲5|-|1.00E+10|0.000123|0.3333333333|123456789012|1.01|3|3.14|3.0|005|1234-5678|1234-56-7890|1,500|1,500千円|1/4|1 1/2|42人|第42回|2026/12/26|2026年12月26日|令和8年12月26日|昭和64年1月7日|R1.5.1|3:04 PM|15:04:05|12/26(土)|2026-12-26 15:04:05|26-Dec-26|36:00|00:55|March 1, 2026|Sunday|1E-07|123456.789|0.00|100.00|大|1,234.5 円|7|0.3|1E+21|$12,345.68|0|");
check("hidden sheet", sheet, /## 隠し \(非表示のシート\)\n見えないシート$/);

// --- Text in any encoding: 東京都,大阪府 / テスト
for (const [code, b] of Object.entries({ "utf-8": "e69db1e4baace983bd2ce5a4a7e998aae5ba9c0ae38386e382b9e383880a", "utf-8 with a mark": "efbbbfe69db1e4baace983bd2ce5a4a7e998aae5ba9c0ae38386e382b9e383880a", "utf-16": "fffe71 67ac4efd902c0027592a969c5e0a00c630b930c8300a00", "utf-16be": "feff67714eac90fd002c5927962a5e9c000a30c630b930c8000a",
  shift_jis: "938c8b9e93732c91e58de3957b0a8365835883670a", "euc-jp": "c5ecb5fec5d42cc2e7bae5c9dc0aa5c6a5b9a5c80a", "iso-2022-jp": "1b2442456c357e45541b28422c1b24424267 3a65495c1b28420a1b2442254625392548 1b28420a" }).map(([k, v]) => [k, v.replaceAll(" ", "")])) check(code, await text("a.csv", hex(b)), "東京都,大阪府\nテスト");
check("windows-1252", await text("a.txt", hex("dc62657267 72f6df656e206bf66e6e656e2053696520fc62657272616766656e2e".replaceAll(" ", ""))), "Übergrößen können Sie überragfen.");

// --- Web pages, letters, rich text
check("HTML", await text("a.html", "<!doctype html><title>題</title><nav><a>menu</a></nav><script>x()</script><main><h1>見出し</h1><p>一つ目の<b>段落</b>&amp;\n続き<ul><li>あ<li>い<ol><li>う</ol></ul><table><tr><th>a<th>b<tr><td>1<td>2</table><pre>x\n  y</pre></main><footer>foot</footer>"), "題\n\n# 見出し\n\n一つ目の段落& 続き\n\n- あ\n- い\n  1. う\n\na | b\n1 | 2\n\n```\nx\n  y\n```");
check("RTF", await text("a.rtf", "{\\rtf1\\ansi\\ansicpg932\\deff0{\\fonttbl{\\f0\\fcharset128 MS Mincho;}}{\\info{\\title no}}\\pard\\f0 \\'93\\'8c\\'8b\\'9e and \\u12354?\\par{\\listtext\\'b7\\tab}item\\par\\trowd a\\cell b\\cell\\row}"), "東京 and あ\n- item\na | b");
check("letter", await text("a.eml", `From: =?utf-8?B?5bGx55Sw?= <y@example.com>\r\nSubject: =?iso-2022-jp?B?GyRCJUYlOSVIGyhC?=\r\nMIME-Version: 1.0\r\nContent-Type: multipart/mixed; boundary="x"\r\n\r\n--x\r\nContent-Type: multipart/alternative; boundary=y\r\n\r\n--y\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\n=E3=81=82 a=\r\nb\r\n--y\r\nContent-Type: text/html\r\n\r\n<p>no</p>\r\n--y--\r\n--x\r\nContent-Type: application/pdf\r\nContent-Disposition: attachment; filename*=utf-8''%E8%A1%A8.pdf\r\n\r\nJVBE\r\n--x--\r\n`),
  "件名: テスト\n差出人: 山田 <y@example.com>\n\nあ ab\n\n添付ファイル: 表.pdf");

// --- What cannot be read says why
const zip = files => {  // {name: [text or bytes, size it claims]}
  const body = [], list = []; let at = 0; const w = (...v) => { const b = Buffer.alloc(v.reduce((n, [, k]) => n + k, 0)); let p = 0; for (const [x, k] of v) p = b.writeUIntLE(x, p, k); return b; };
  for (const [name, data] of Object.entries(files)) { const n = Buffer.from(name), z = deflateRawSync(Buffer.from(data)), h = [[20, 2], [0, 2], [8, 2], [0, 4], [0, 4], [z.length, 4], [data.length, 4], [n.length, 2], [0, 2]]; list.push(w([0x02014b50, 4], [20, 2], ...h, [0, 6], [0, 4], [at, 4]), n); body.push(w([0x04034b50, 4], ...h), n, z); at += 30 + n.length + z.length; }
  const l = Buffer.concat(list); return Buffer.concat([...body, l, w([0x06054b50, 4], [0, 4], [list.length / 2, 2], [list.length / 2, 2], [l.length, 4], [at, 4], [0, 2])]);
};
check("large file", await read({ name: "a.pdf", size: 5e8 }).catch(e => e.message), /^大きすぎます \(477MB\)/);
for (const [name, data, why] of [["empty.txt", "", /^空の/], ["a.dat", Uint8Array.from({ length: 4000 }, (_, i) => i * i % 251), /^文字のファイルではない/], ["a.png", hex("89504e470d0a1a0a0000000d"), /^画像/], ["a.exe", "MZ\0\0", /^プログラム/], ["a.zip", zip({ "b/c.txt": "x" }), /ZIP.*b\/c\.txt/], ["a.doc", Buffer.concat([hex("d0cf11e0a1b11ae1"), Buffer.alloc(900), Buffer.from("WordDocument", "utf16le")]), /古い形式のWord/],
  ["a.docx", load("note.docx").subarray(0, 5000), /^壊れています/], ["a.pdf", "%PDF-1.4\nnothing here", /^壊れています/]]) check(name, await fault(name, data), why);

// --- Damaged and malicious files end soon, with text or with a sentence for the user
const began = performance.now(), quick = async (what, name, data) => { const t = process.cpuUsage(), r = await fault(name, data), { user, system } = process.cpuUsage(t); if (user + system > 2e7) check(what + " takes long", `${user + system} µs`, "less"); return r; };
check("PDF without its end", await quick("cut", "a.pdf", pdf.subarray(0, pdf.length * .97 | 0)), /^read: 会議の記録/);
check("zip bomb", await quick("bomb", "a.docx", zip({ "[Content_Types].xml": "<Types/>", "word/document.xml": Buffer.concat([Buffer.from("<w:document><w:body>"), Buffer.alloc(150 << 20, "<w:p><w:r><w:t>a</w:t></w:r></w:p>")]) })), /大きく|^read: a/);
check("deep nesting", await quick("nesting", "a.html", "<div>".repeat(1e5) + "text"), /text$/);
let seed = 1; const random = k => (seed = seed * 48271 % 2147483647) % k;
for (const name of ["note.pdf", "vertical.pdf", "note.docx", "sheet.xlsx", "slides.pptx", "note.odt"]) for (let i = 0; i < 25; i++) {
  const b = Buffer.from(load(name)); for (let k = 1 + random(30); k--;) { const p = random(b.length); if (random(3)) b[p] = random(256); else b.copyWithin(p, random(b.length), Math.min(b.length, p + random(400))); }
  const r = await quick(`${name} damaged ${i}`, name, b); check(`${name} damaged ${i}`, r, /^read: |[ぁ-ん].*。/s);
}
console.log(`${n - bad} of ${n} checks passed, ${Math.round(performance.now() - began)} ms for the damaged files`); process.exit(bad ? 1 : 0);
