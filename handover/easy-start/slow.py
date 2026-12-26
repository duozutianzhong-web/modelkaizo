# slow hub: 2 MB/s
import http.server,json,hashlib,re,time,sys
data=open(sys.argv[1],'rb').read()
class H(http.server.BaseHTTPRequestHandler):
    def log_message(s,*a): print(s.path[:60], s.headers.get('Range'), flush=True)
    def do_GET(s):
        s.log_message()
        if s.path.startswith('/api'):
            b=json.dumps({'sha':'c0ffee','gated':False,'cardData':{'license':'mit'},'gguf':{'architecture':'llama'},'siblings':[{'rfilename':'m.gguf','size':len(data),'lfs':{'sha256':hashlib.sha256(data).hexdigest()}}]}).encode(); s.send_response(200); s.send_header('Content-Length',len(b)); s.end_headers(); s.wfile.write(b); return
        r=s.headers.get('Range'); a=int(r.split('=')[1].split('-')[0]) if r else 0
        s.send_response(206 if a else 200); s.send_header('Content-Length',len(data)-a)
        if a: s.send_header('Content-Range',f'bytes {a}-{len(data)-1}/{len(data)}')
        s.end_headers()
        for i in range(a,len(data),1<<18): s.wfile.write(data[i:i+(1<<18)]); time.sleep(0.125)
http.server.ThreadingHTTPServer(('127.0.0.1',18591),H).serve_forever()
