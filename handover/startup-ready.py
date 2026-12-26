# ready.py PORT: prints how long it takes until the page is there, and until the model is no longer busy
import sys, time, json, urllib.request
t0 = time.time(); page = None
while True:
    try:
        if page is None: urllib.request.urlopen(f"http://127.0.0.1:{sys.argv[1]}/", timeout=5).read(); page = time.time() - t0
        s = json.load(urllib.request.urlopen(f"http://127.0.0.1:{sys.argv[1]}/api/status", timeout=5))
        if not s["busy"]: break
    except OSError: pass
    time.sleep(0.02)
print(f"page {page:.2f} ready {time.time()-t0:.2f}", file=sys.stderr)
