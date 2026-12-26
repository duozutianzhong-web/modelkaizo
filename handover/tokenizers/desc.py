import sys, json, lzma, os
for p in sys.argv[1:]:
    j = json.load(lzma.open(p)); m = j['model']; n = os.path.basename(p)[:-8]
    print('==', n, 'norm', json.dumps(j.get('normalizer'), ensure_ascii=False)); print('   pre', json.dumps(j.get('pre_tokenizer'), ensure_ascii=False)); print('   dec', json.dumps(j.get('decoder'), ensure_ascii=False)[:300])
    print('   model', {k: v for k, v in m.items() if k not in ('vocab', 'merges')}, len(m['vocab']), len(m.get('merges', [])))
    a = [x for x in j['added_tokens'] if not x['special']]; print('   added', len(j['added_tokens']), 'not special', len(a), [(x['content'], x['normalized'], x['lstrip'], x['rstrip'], x['single_word']) for x in a[:8]], 'strips', sum(x['lstrip'] or x['rstrip'] or x['single_word'] for x in j['added_tokens']), 'normalized', sum(x['normalized'] for x in j['added_tokens']))
