// Turns a file into text, in the browser. Loaded by index.html when the first file is attached.
// read(file, progress) returns {name, kind: "text", text}; progress gets numbers from 0 to 1. What cannot be read throws an Error that says why.
const no = why => { throw new Error(why); };
export async function read(file, progress) {
  const b = new Uint8Array(await file.arrayBuffer()), wide = b[0] == 0xff && b[1] == 0xfe ? "utf-16le" : b[0] == 0xfe && b[1] == 0xff ? "utf-16be" : ""; progress?.(.5);
  for (const c of wide ? [wide] : ["utf-8", "euc-jp", "shift_jis"]) try {
    const text = new TextDecoder(c, { fatal: true }).decode(b);
    if (!/[\x00-\x08\x0e-\x1a\x1c-\x1f]/.test(text)) return { name: file.name, kind: "text", text: text.replace(/\r\n?/g, "\n") };
  } catch {}
  no("文字として読めません。文章・コード・CSVなど、文字だけのファイルを添付できます。");
}
