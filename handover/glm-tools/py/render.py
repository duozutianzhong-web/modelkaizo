import json,sys,os
from jinja2.sandbox import ImmutableSandboxedEnvironment
env=ImmutableSandboxedEnvironment(trim_blocks=True,lstrip_blocks=True,extensions=['jinja2.ext.loopcontrols'])
def tj(x,ensure_ascii=False,indent=None,separators=None,sort_keys=False): return json.dumps(x,ensure_ascii=ensure_ascii,indent=indent,separators=separators,sort_keys=sort_keys)
env.filters['tojson']=tj
def rx(m): raise RuntimeError(m)
env.globals['raise_exception']=rx
D=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T={n:env.from_string(open(os.path.join(D,p)).read()) for n,p in (('hf','off/chat_template.jinja'),('gguf','tmpl.keep'))}
ws={"name":"web_search","description":"Search.","parameters":{"type":"object","properties":{"goal":{"type":"string"},"queries":{"type":"string"}},"required":["goal","queries"]}}
tools=[{"type":"function","function":ws}]
U=lambda s:{"role":"user","content":s}
A=lambda s,r=None,**k:dict({"role":"assistant","content":s},**({'reasoning_content':r} if r else {}),**k)
call={"id":"c1","type":"function","function":{"name":"web_search","arguments":{"goal":"As of 2026-12-26, X","queries":"a\nb"}}}
cases={
 'plain':dict(messages=[U("Hi")]),
 'nothink':dict(messages=[U("Hi")],enable_thinking=False),
 'low':dict(messages=[U("Hi")],reasoning_effort='low'), 'high':dict(messages=[U("Hi")],reasoning_effort='high'), 'medium':dict(messages=[U("Hi")],reasoning_effort='medium'),
 'nothink_low':dict(messages=[U("Hi")],enable_thinking=False,reasoning_effort='low'),
 'none':dict(messages=[U("Hi")],reasoning_effort='none'),
 'history':dict(messages=[U("Hi"),A(" Hello \n",r="  hm \n"),U("again")],reasoning_effort='high'),
 'history_nothink':dict(messages=[U("Hi"),A("Hello"),U("again")],enable_thinking=False,reasoning_effort='low'),
 'system':dict(messages=[{"role":"system","content":"S"},U("Hi")],reasoning_effort='low',enable_thinking=False),
 'tools':dict(messages=[{"role":"system","content":"S"},U("Hi")],tools=tools,reasoning_effort='low'),
 'call':dict(messages=[U("Hi"),A("",tool_calls=[call]),{"role":"tool","tool_call_id":"c1","content":"R1"},],tools=tools,reasoning_effort='low',enable_thinking=False),
 'call_think':dict(messages=[U("Hi"),A("ok",r="hm",tool_calls=[call]),{"role":"tool","tool_call_id":"c1","content":"R1"},A("done",r="so"),U("next")],tools=tools,reasoning_effort='high'),
}
for n,c in cases.items():
    r={}
    for t in T:
        try: r[t]=T[t].render(add_generation_prompt=True,**c)
        except Exception as e: r[t]='ERROR '+repr(e)
    print('##',n,'' if r['hf']==r['gguf'] else 'DIFFERENT'); print(repr(r['hf'])); 
    if r['hf']!=r['gguf']: print('GGUF:',repr(r['gguf']))
