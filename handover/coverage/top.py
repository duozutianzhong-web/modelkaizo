import json,sys,urllib.request,urllib.parse,time
out={}
def get(u):
    r=urllib.request.Request(u,headers={"User-Agent":"modelkaizo-check/1"})
    with urllib.request.urlopen(r,timeout=60) as f: return json.load(f),f.headers.get("link","")
for tag in ["text-generation","image-text-to-text","any-to-any",""]:
    u="https://huggingface.co/api/models?"+urllib.parse.urlencode([("filter","gguf")]+([("pipeline_tag",tag)] if tag else [])+[("sort","downloads"),("limit","200" if tag!="any-to-any" else "50")]+[("expand[]",x) for x in ["gguf","downloads","pipeline_tag","tags"]])
    d,_=get(u)
    for m in d:
        g=m.get("gguf") or {}; out[m["id"]]=dict(id=m["id"],downloads=m.get("downloads",0),tag=m.get("pipeline_tag"),arch=g.get("architecture"),total=g.get("total"),ctx=g.get("context_length"),bos=g.get("bos_token"),eos=g.get("eos_token"),tags=m.get("tags"))
    time.sleep(1)
l=sorted(out.values(),key=lambda m:-m["downloads"]); json.dump(l,open(sys.argv[1],"w"),ensure_ascii=False,indent=0)
for m in l: print(m["downloads"],m["id"],m["tag"],m["arch"],m["total"],sep="\t")
