import sys, glob; sys.path.insert(0, sys.argv[1]); sys.path.insert(0, sys.argv[2])
import sentencepiece as spm, mkp, lzma, os, collections
from sentencepiece import sentencepiece_model_pb2 as pb
for f in sorted(glob.glob(sys.argv[3] + '/*.spm')):
    m = pb.ModelProto(); m.ParseFromString(open(f, 'rb').read()); t, n = m.trainer_spec, m.normalizer_spec
    sc = [p.score for p in m.pieces if p.type == 1]; print(os.path.basename(f), 'type', t.model_type, 'norm', n.name, len(n.precompiled_charsmap), 'prefix', n.add_dummy_prefix, 'collapse', n.remove_extra_whitespaces, 'esc', n.escape_whitespaces, 'suffix', t.treat_whitespace_as_suffix, 'frac', any(s != int(s) for s in sc), collections.Counter(p.type for p in m.pieces), 'dups', len(sc) - len(set(sc)), min(sc))
