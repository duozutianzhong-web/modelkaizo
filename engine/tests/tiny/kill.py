# Stops the program at random moments while it chats: kill.py PROGRAM [KILLS] [SEED]
# Nothing that was answered may be lost, and the conversation must go on word for word as one that was never interrupted.
import os, random, sys, tempfile, threading, time
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.dirname(here))
from tools import *
program = os.path.abspath(sys.argv[1]); kills = int(sys.argv[2]) if len(sys.argv) > 2 else 30; seed = int(sys.argv[3]) if len(sys.argv) > 3 else time.time_ns() % 100000
def question(i): r = random.Random(i); return f'{i}: ' + ' '.join(f'w{r.randrange(997)}' for _ in range(r.choice((5, 20, 60))))
def chat(pack, folder, turns=14):
    words = lambda m: [(x['role'], x['text'], x.get('think', '')) for x in m]; rng = random.Random(seed)
    with Server(program, pack, folder, '--ctx', '4096', '--search', 'off') as s:
        id = ''; t = time.time()
        for i in range(turns): id = s.say(id, question(i), max_tokens=60).id
        took = (time.time() - t) / turns; want = words(s.get('/api/chats/' + id)['messages']); left, seen, conversations = kills, {}, 0
        while left > 0:
            id = s.say('', question(0), max_tokens=60).id; i = 1; conversations += 1
            while i < turns:
                def ask():
                    try: s.say(id, **a, max_tokens=60)
                    except Exception: pass  # stopped in the middle
                again = rng.random() < 0.2; a = dict(again=True) if again else dict(text=question(i)); i += not again; hit = left > 0 and rng.random() < 0.7
                if hit: j = threading.Thread(target=ask); j.start(); time.sleep(rng.random() * took * 1.4); s.end(); j.join(); s.start(); left -= 1
                else: s.say(id, **a, max_tokens=60)
                m = s.get('/api/chats/' + id)['messages']; n = 2 * i  # what the conversation should have now
                if words(m[:n - 2]) != want[:n - 2]: raise RuntimeError(f'answers were lost or changed after question {i}: {len(m)} messages')
                if len(m) == n and not hit and words(m) != want[:n]: raise RuntimeError(f'another answer to question {i}')
                kind = 'whole' if len(m) == n and words(m) == want[:n] else ('nothing arrived', 'the question', 'part of the answer')[len(m) - n + 2]; seen[kind] = seen.get(kind, 0) + hit
                if kind != 'whole': s.say(id, question(i - 1), again=kind != 'nothing arrived', max_tokens=60)
                if words(s.get('/api/chats/' + id)['messages']) != want[:n]: raise RuntimeError(f'question {i} is answered differently after a stop: {kind}')
        return f'{conversations} conversations, {took * 1000:.0f} ms per turn, left behind: {seen}'
print('seed', seed, flush=True); check = Checks()
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    for arch in ('qwen4exp', 'glm5-next', 'qwen35', 'llama'):  # block memory with delta nets, delta nets in the common transformer, and that alone
        try: check(True, f'{arch:12} {chat(make(program, d, arch, arch), os.path.join(d, "chats-" + arch))}')
        except Exception as e: check(False, arch, repr(e))
sys.exit(check.bad != 0)
