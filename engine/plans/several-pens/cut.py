# cut(): where a part of an answer ends that runs on, as in the deciding round (27 December, frozen before its requests were run)
import re
def cut(t):  # a part ends at a foreign heading, a rule or a printed call; with a call goes what announced it
    h, _, b = t.partition('\n'); m = re.search(r'\n#{1,6} |\n *(?:-{3,}|\*{3,}|_{3,}|={3,}) *(?=\n|$)|<function|<tool_call|</?parameter|web_search', b)
    if not m: return t.strip()
    b = b[:m.start()]
    if not m[0].startswith('\n'): b = b[:max(b.rfind('\n\n'), b.rfind('\n- '))] if not b.rstrip().split('\n')[-1].startswith('- ') else b
    return (h + '\n' + b).strip()
need = {(j['id'], s) for j in J for s in j['seeds']}
