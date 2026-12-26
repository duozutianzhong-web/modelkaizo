import sys, lzma, os; T, name = sys.argv[1:3]; sys.path[:0] = [T + '/src', T + '/py']; import mkp
from sentencepiece import sentencepiece_model_pb2 as P
m = P.ModelProto(); m.ParseFromString(open(f'{T}/dat/{name}.spm', 'rb').read())
d = dict(ints={'add_space_prefix': [int(m.normalizer_spec.add_dummy_prefix)]}, texts={'architecture': b'llama', 'tokenizer': b'llama', 'splitting': b'default'}, merges=[], tokens=[p.piece.replace('\u2581', ' ') if p.type == 4 else p.piece for p in m.pieces], types=[p.type for p in m.pieces], scores=[p.score for p in m.pieces])
mkp.write('/dev/shm/mktok-x.mkp', d); lzma.open(f'{T}/dat/{name}.mkp.xz', 'wb', preset=3).write(open('/dev/shm/mktok-x.mkp', 'rb').read()); os.remove('/dev/shm/mktok-x.mkp')
print(name, len(d['tokens']), d['ints'], {k: d['types'].count(k) for k in set(d['types'])}, 'type', m.trainer_spec.model_type, 'norm', m.normalizer_spec.name, len(m.normalizer_spec.precompiled_charsmap), m.normalizer_spec.remove_extra_whitespaces, m.normalizer_spec.escape_whitespaces)
