# say.py PORT CHAT SEARCH MAXTOK QUESTION: waits until the server answers; prints the times
import sys, json, time, urllib.request
port, chat, search, most, q = sys.argv[1:]; t0 = time.time()
r = urllib.request.Request(f"http://127.0.0.1:{port}/api/send", json.dumps({"chat": chat, "text": q, "options": {"effort": "off", "temperature": 0, "search": search == "1", "max_tokens": int(most)}}).encode(), {"Content-Type": "application/json"}); text = ""; first = None
for l in urllib.request.urlopen(r, timeout=300):
    if not l.startswith(b"data: "): continue
    e = json.loads(l[6:]); k = e["type"]
    if k == "chat": chat = e["id"]
    elif k == "text": text += e["delta"]; first = first or time.time() - t0
    elif k == "error": print("!", e["message"])
    elif k == "done": print(f"first {first and round(first,2)} done {time.time()-t0:.2f} read {e['read_tokens']} in {e['read_seconds']:.2f} wrote {e['tokens']} in {e['seconds']:.2f}", file=sys.stderr)
print(chat); print("A:", text.replace("\n", "|"), file=sys.stderr)
