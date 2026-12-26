import socket,json,time,urllib.request,sys
port=int(sys.argv[1]); pid=open(sys.argv[2]).read().strip(); n=int(sys.argv[3])
b=json.dumps({"chat":"a1","text":"hello","options":{"max_tokens":1000000,"temperature":0}}).encode()
s=socket.socket(); s.setsockopt(socket.SOL_SOCKET,socket.SO_RCVBUF,2048); s.connect(("127.0.0.1",port))
s.sendall(b"POST /api/send HTTP/1.1\r\nHost: localhost:%d\r\nContent-Type: application/json\r\nContent-Length: %d\r\n\r\n"%(port,len(b))+b)
st=lambda: json.load(urllib.request.urlopen(f"http://localhost:{port}/api/status"))
for i in range(n): 
    time.sleep(5); 
    if i==n-3: urllib.request.urlopen(urllib.request.Request(f"http://localhost:{port}/api/stop",b"{}",{"Content-Type":"application/json"})).read(); print("stop pressed")
    print(i*5+5, st()["busy"], open(f"/proc/{pid}/stat").read().split()[13], end=" | ", flush=True)
s.close(); time.sleep(1); print("closed", st()["busy"])
