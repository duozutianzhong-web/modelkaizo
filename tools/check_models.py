#!/usr/bin/env python3
"""Finds out whether the engine can use models from Hugging Face, without downloading them.

Only the beginning of each GGUF file is fetched: its description, tokenizer and list of tensors, 1 to 30MB. From it a
hollow file of the full size is made that takes no space on the disk, and `modelkaizo check` looks at that.

    tools/check_models.py --engine build/modelkaizo unsloth/Qwen3-4B-GGUF https://huggingface.co/…/x.gguf local.gguf
    tools/check_models.py --engine build/modelkaizo --top 100 --table table.md

A repository may name the file it means, OWNER/NAME:Q8_0; without that one of about 4 bits per weight is taken.
Everything that comes from there is untrusted: every length is bounded, and nothing of it is ever run."""
import argparse, collections, hashlib, json, os, re, struct, subprocess, sys, tempfile, time, urllib.error, urllib.parse, urllib.request, zlib

HUB = os.environ.get("HF_ENDPOINT", "https://huggingface.co")
MOST_HEADER, MOST_LIST, MOST_TEXT = 256 << 20, 1 << 24, 1 << 26
PREFERRED = ["Q4_K_M", "Q4_K_S", "Q4_K_L", "Q4_K_XL", "Q4_K", "IQ4_XS", "Q4_0", "Q3_K", "IQ3", "Q5_K", "Q2_K", "IQ2", "Q6_K", "Q8_0", "MXFP4", ""]
TABLE = re.compile(r"(^|[-_/])(n|en)gram[-_./]", re.I)  # in some repositories a file of its own for all sizes of a model
NOT_MODELS = re.compile(r"mmproj|imatrix|dflash|eagle|(^|/)(mtp|draft|lora|adapter|vae|clip|vision|projector)[-_./]|[-_](draft|vae|lora|vocab)\.gguf$", re.I)


class Refused(Exception):
    pass


def fetch(url, start=None, end=None):
    """One request at a time; waits when the server says that there were too many."""
    for attempt in range(6):
        headers = {"User-Agent": "modelkaizo-check"}
        if start is not None:
            headers["Range"] = f"bytes={start}-{end - 1}"
        try:
            with urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=90) as r:
                if start is not None and r.status != 206:
                    raise Refused("the server does not send parts of files")
                size, limit = r.headers.get("Content-Range", "").rpartition("/")[2], re.search(r"r=(\d+);t=(\d+)", r.headers.get("RateLimit", ""))
                data = r.read((end - start if start is not None else MOST_HEADER) + 1)
                if limit and int(limit[1]) < 30:  # leave some to others at this address
                    time.sleep(min(330, int(limit[2])))
                return data, int(size) if size.isdigit() else None, r.geturl()
        except urllib.error.HTTPError as e:
            if e.code == 416 and start == 0:
                raise Refused("empty file")
            if e.code in (401, 403, 404, 416):
                raise Refused({401: "not public", 403: "not public", 404: "not there"}.get(e.code, str(e)))
            reset = re.search(r"t=(\d+)", e.headers.get("RateLimit", "") or "")
            wait = e.headers.get("Retry-After", "")
            time.sleep(min(330, int(wait) if wait.isdigit() else int(reset[1]) + 1 if e.code == 429 and reset else 3 << attempt))
        except (urllib.error.URLError, TimeoutError, ConnectionError, OSError):
            time.sleep(3 << attempt)
    raise Refused("no answer")


class Remote:
    """The beginning of a file, fetched as far as it is read."""
    def __init__(self, url):
        self.url, self.size, self.data = url, None, b""

    def upto(self, n):
        if n > MOST_HEADER:
            raise ValueError("the header is longer than any known one")
        while len(self.data) < n:
            if self.size is not None and len(self.data) >= self.size:
                raise ValueError("the file ends within its header")
            start = len(self.data)
            end = max(n, start + (1 << 18 if start == 0 else min(8 << 20, 4 * start)))
            data, size, self.url = fetch(self.url, start, min(end, self.size) if self.size else end)
            if not data or size is None or (self.size is not None and size != self.size):
                raise Refused("the server's answer makes no sense")
            self.data += data
            self.size = size


class Local(Remote):
    def __init__(self, path):
        self.size, self.data, self.file = os.path.getsize(path), b"", open(path, "rb")

    def upto(self, n):
        if n > min(self.size, MOST_HEADER):
            raise ValueError("the file ends within its header")
        if len(self.data) < n:
            self.data += self.file.read(max(n - len(self.data), 8 << 20))


class Header:
    """Finds where a GGUF header ends, and what the choice of files and the table need."""
    SCALARS = {0: "B", 1: "b", 2: "H", 3: "h", 4: "I", 5: "i", 6: "f", 7: "?", 10: "Q", 11: "q", 12: "d"}

    def __init__(self, source):
        self.source, self.at, self.meta, self.large = source, 0, {}, []  # large: places of long lists, which many models share
        source.upto(24)
        magic, version, tensors, pairs = struct.unpack_from("<4sIQQ", source.data)
        if magic != b"GGUF" or version not in (2, 3):
            raise ValueError("not a GGUF file of version 2 or 3")
        if tensors > 1 << 20 or pairs > 1 << 16:
            raise ValueError("impossible number of tensors")
        self.at = 24
        for _ in range(pairs):
            key, kind, begin = self.text().decode("utf-8", "replace"), self.one("I"), self.at
            if kind == 8:
                self.meta[key] = self.text().decode("utf-8", "replace")
            elif kind == 9:
                self.meta[key] = self.list()
            else:
                self.meta[key] = self.one(self.scalar(kind))
            if self.at - begin > 1 << 16:
                self.large.append((begin, self.at))
        self.types = collections.Counter()
        for _ in range(tensors):
            self.text()
            rank = self.one("I")
            if not 1 <= rank <= 4:
                raise ValueError("a tensor has an impossible shape")
            self.take(8 * rank)
            self.types[self.one("I")] += 1
            self.take(8)
        source.data = source.data[:self.at]

    def scalar(self, kind):
        if kind not in self.SCALARS:
            raise ValueError("unknown kind of value")
        return self.SCALARS[kind]

    def take(self, n):
        self.source.upto(self.at + n)
        self.at += n
        return self.at - n

    def one(self, code):
        at = self.take(struct.calcsize("<" + code))
        return struct.unpack_from("<" + code, self.source.data, at)[0]

    def text(self):
        n = self.one("Q")
        if n > MOST_TEXT:
            raise ValueError("impossible length of a text")
        begin = self.take(n)
        return self.source.data[begin:self.at]

    def list(self):  # only its length is of interest
        kind, n = self.one("I"), self.one("Q")
        if n > MOST_LIST:
            raise ValueError("impossible length of a list")
        if kind == 8:
            for _ in range(n):
                self.text()
        else:
            self.take(n * struct.calcsize("<" + self.scalar(kind)))
        return n


class Cache:
    """Headers seen before. Models of one family have the same tokenizer, so long lists are kept once."""
    def __init__(self, folder):
        self.folder = folder

    def path(self, name):
        return os.path.join(self.folder, hashlib.sha256(name.encode()).hexdigest()[:32])

    def get(self, name, seconds=float("inf")):
        if not self.folder or not os.path.exists(self.path(name)) or time.time() - os.path.getmtime(self.path(name)) > seconds:
            return None
        out = b""
        with open(self.path(name), "rb") as f:
            index, rest = json.loads(f.readline()), zlib.decompress(f.read())
        at = 0
        for n, part in index["parts"]:
            if part:
                with open(os.path.join(self.folder, part), "rb") as f:
                    out += zlib.decompress(f.read())
            else:
                out += rest[at:at + n]
                at += n
        return out, index["size"]

    def put(self, name, data, size, large):
        if not self.folder:
            return
        parts, rest, at = [], b"", 0
        for a, b in large + [(len(data), len(data))]:
            parts.append((a - at, ""))
            rest += data[at:a]
            if b > a:
                part = hashlib.sha256(data[a:b]).hexdigest()[:32] + ".part"
                if not os.path.exists(os.path.join(self.folder, part)):
                    with open(os.path.join(self.folder, part), "wb") as f:
                        f.write(zlib.compress(data[a:b], 9))
                parts.append((b - a, part))
            at = b
        with open(self.path(name), "wb") as f:
            f.write(json.dumps({"size": size, "parts": parts}).encode() + b"\n" + zlib.compress(rest, 9))


def header_of(name, cache):
    """name: an address or a path. Returns the bytes of the header, the size of the file and what the header says."""
    if not name.startswith("https://"):
        source = Local(name)
        h = Header(source)
        return source.data, source.size, h
    if known := cache.get(name):
        source = Remote(name)
        source.data, source.size = known
        return *known, Header(source)
    source = Remote(name)
    h = Header(source)
    cache.put(name, source.data, source.size, h.large)
    return source.data, source.size, h


def files_of(repo, wanted, cache):
    """The GGUF files of one model in a repository, all parts of it, and how often it was downloaded."""
    info = cache.get(url := f"{HUB}/api/models/{urllib.parse.quote(repo)}", 86400)
    if not info:
        info = fetch(url)
        cache.put(url, info[0], len(info[0]), [])
    info = json.loads(info[0])
    models, tables = collections.defaultdict(list), []
    for f in info.get("siblings", []):
        n = f.get("rfilename", "")
        if n.lower().endswith(".gguf") and not NOT_MODELS.search(n):
            if TABLE.search(n):
                tables.append(n)
                continue
            models[re.sub(r"-\d{5}-of-\d{5}(?=\.gguf$)", "", n, flags=re.I)].append(n)
    names = [n for n in models if wanted.lower() in n.lower()]
    if not names:
        raise Refused("no GGUF file" + (f" with {wanted}" if wanted else " of a model"))
    rank = lambda n: next(i for i, q in enumerate(PREFERRED) if q.lower() in os.path.basename(n).lower())
    best = min(names, key=lambda n: ("mtp" in n.lower(), rank(n), len(n), n))  # mtp: often only the extra layers
    parts = sorted(models[best])
    count = re.search(r"-of-(\d{5})\.gguf$", parts[0], re.I)
    if tables and (not count or len(parts) < int(count[1])):
        parts.append(min(tables, key=lambda n: (rank(n), len(n), n)))
    return parts, info.get("downloads", 0)


def local_parts(path):
    m = re.search(r"-(\d{5})-of-(\d{5})\.gguf$", path)
    return [path] if not m else [f"{path[:m.start()]}-{i:05d}-of-{m[2]}.gguf" for i in range(1, int(m[2]) + 1)]


def check(what, a, cache):
    """What the engine says about a model, as a dictionary."""
    r = {"model": what}
    repo, _, wanted = what.partition(":")
    try:
        if os.path.exists(what):
            names = local_parts(what)
        elif what.startswith("https://"):
            names = [n.split("?")[0].replace("/blob/", "/resolve/") for n in local_parts(what)]
        else:
            if not re.fullmatch(r"[\w.-]+/[\w.-]+", repo):
                raise Refused("not a repository, an address or a file")
            files, r["downloads"] = files_of(repo, wanted, cache)
            names = [f"{HUB}/{repo}/resolve/main/{urllib.parse.quote(f)}" for f in files]
        r["file"] = urllib.parse.unquote(os.path.basename(names[0]))
        with tempfile.TemporaryDirectory(dir=a.dir) as folder:
            paths, types, r["bytes"], r["header"] = [], collections.Counter(), 0, 0
            for i, n in enumerate(names):
                data, size, h = header_of(n, cache)
                r["bytes"] += size
                r["header"] += len(data)
                types += h.types
                if i == 0:
                    r["architecture"] = str(h.meta.get("general.architecture", ""))[:64]
                    r["tokenizer"] = f"{h.meta.get('tokenizer.ggml.model', '')}/{h.meta.get('tokenizer.ggml.pre', '')}"[:64]
                paths.append(os.path.join(folder, f"model-{i + 1:05d}-of-{len(names):05d}.gguf" if len(names) > 1 else "model.gguf"))
                with open(paths[-1], "wb") as f:
                    f.write(data)
                    f.truncate(size)
            r["types"] = dict(types)
            if a.engine:
                p = subprocess.run([a.engine, "check", *paths, "--json", "1", "--ram", str(a.ram)], capture_output=True, timeout=120)
                line = p.stdout.decode("utf-8", "replace").strip().rpartition("\n")[2]
                r["engine"] = json.loads(line) if line.startswith("{") else {"problems": [{"kind": "crash", "what": p.stderr.decode("utf-8", "replace")[-300:] or f"exit {p.returncode}"}]}
    except Refused as e:
        r["error"] = str(e)
    except (ValueError, KeyError, TypeError, struct.error, subprocess.TimeoutExpired, OSError) as e:
        r["error"] = f"{type(e).__name__}: {e}"[:200]
    return r


def top(n):
    """The most downloaded repositories with GGUF files that hold a text model."""
    seen = {}
    for kind in ("text-generation", "image-text-to-text", "any-to-any", ""):
        q = [("filter", "gguf"), ("sort", "downloads"), ("limit", str(min(1000, 3 * n))), ("expand[]", "gguf"), ("expand[]", "downloads"), ("expand[]", "pipeline_tag")] + ([("pipeline_tag", kind)] if kind else [])
        for m in json.loads(fetch(f"{HUB}/api/models?" + urllib.parse.urlencode(q))[0]):
            if kind or m.get("pipeline_tag") is None:
                seen[m["id"]] = m.get("downloads", 0)
    return [m for m, _ in sorted(seen.items(), key=lambda x: -x[1])[:n]]


def clean(s):  # names come from outside: nothing in them may steer a terminal
    return re.sub(r"[\x00-\x1f\x7f-\x9f]", " ", str(s))


def table(rows):
    cell = lambda s: re.sub(r"[|`<>\[\]]", " ", clean(s))[:220]
    out = ["| downloads | model | file | architecture | runs | why not |", "|---|---|---|---|---|---|"]
    for r in sorted(rows, key=lambda r: -r.get("downloads", 0)):
        e = r.get("engine", {})
        why = r.get("error") or "; ".join(p["what"] for p in e.get("problems", []))
        out.append("| " + " | ".join(cell(x) for x in (r.get("downloads", ""), r["model"], r.get("file", ""), r.get("architecture", ""), "?" if "error" in r else "no" if why else "yes", why)) + " |")
    return "\n".join(out) + "\n"


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("models", nargs="*")
    p.add_argument("--engine", help="the modelkaizo program; without it the headers are only fetched")
    p.add_argument("--list", help="file with one model per line")
    p.add_argument("--top", type=int, default=0, help="also the N most downloaded ones")
    p.add_argument("--ram", type=float, default=5)
    p.add_argument("--cache", help="folder that keeps the headers for the next time")
    p.add_argument("--dir", help="folder for the hollow files; it must be on a disk that supports them")
    p.add_argument("--table", help="write the result as a Markdown table")
    p.add_argument("--json", help="write everything, one model per line")
    a = p.parse_args()
    models = list(a.models)
    if a.list:
        with open(a.list, encoding="utf-8") as f:
            models += [x.split()[0] for x in f if x.strip() and not x.startswith("#")]
    if a.top:
        models += top(a.top)
    if a.cache:
        os.makedirs(a.cache, exist_ok=True)
    cache, rows = Cache(a.cache), []
    for m in dict.fromkeys(models):
        r = check(m, a, cache)
        rows.append(r)
        problems = [r["error"]] if "error" in r else [x["what"] for x in r.get("engine", {}).get("problems", [])]
        print("ok " if not problems and a.engine else "?  " if "error" in r or not a.engine else "NO ", m, clean(r.get("architecture", "")), clean("; ".join(problems))[:300], flush=True)
        if a.json:
            with open(a.json, "w", encoding="utf-8") as f:
                f.writelines(json.dumps(x, ensure_ascii=False) + "\n" for x in rows)
        if a.table:
            with open(a.table, "w", encoding="utf-8") as f:
                f.write(table(rows))
    return 0 if all("error" not in r and not r.get("engine", {}).get("problems") for r in rows) else 1


if __name__ == "__main__":
    sys.exit(main())
