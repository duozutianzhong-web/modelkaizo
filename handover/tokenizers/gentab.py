import re, sys
D = sys.argv[1]
cat, ccc, dec = {}, {}, {}; first = None
for l in open(D + '/UnicodeData.txt'):
    f = l.split(';'); c = int(f[0], 16)
    if f[1].endswith('First>'): first = c; continue
    for x in range(first if f[1].endswith('Last>') else c, c + 1): cat[x] = f[2]
    if f[3] != '0': ccc[c] = int(f[3])
    if f[5] and f[5][0] != '<': dec[c] = [int(x, 16) for x in f[5].split()]
excl = {int(l.split('#')[0], 16) for l in open(D + '/CompositionExclusions.txt') if l.split('#')[0].strip()}
def rows(items, per):
    return ',\n'.join('  ' + ','.join(items[i:i+per]) for i in range(0, len(items), per))
print("""// Generated from the Unicode 16.0.0 character database. Inclusive code point ranges.
#pragma once
#include <cstdint>
namespace mk {
struct CpRange { uint32_t lo, hi; };""")
def table(name, cps):
    r = []
    for c in sorted(cps):
        if r and r[-1][1] == c - 1: r[-1][1] = c
        else: r.append([c, c])
    print('inline constexpr CpRange %s[%d] = {\n%s\n};' % (name, len(r), rows(['{0x%x,0x%x}' % tuple(x) for x in r], 8)))
for name, test in (('kLetter', 'L'), ('kMark', 'M'), ('kNumber', 'N'), ('kUpper', ('Lu', 'Lt')), ('kLower', ('Ll',)), ('kPunctuation', 'P'), ('kSymbol', 'S')):
    table(name, [c for c, k in cat.items() if (k in test if isinstance(test, tuple) else k[0] in test)])
table('kSpace', [*range(9, 14), 0x85] + [c for c, k in cat.items() if k[0] == 'Z'])
print('// Canonical decompositions: character, its parts (second 0: only one). The high bit marks those that are never put together again.')
print('struct CpParts { uint32_t whole, first, second; };')
items = []
for c in sorted(dec):
    d = dec[c]; no = len(d) == 1 or c in excl or c in ccc or d[0] in ccc
    items.append('{0x%x,0x%x,%s}' % (c | (1 << 31) * no, d[0], '0x%x' % d[1] if len(d) > 1 else '0'))
print('inline constexpr CpParts kParts[%d] = {\n%s\n};' % (len(items), rows(items, 7)))
r = []
for c in sorted(ccc):
    if r and r[-1][1] == c - 1 and r[-1][2] == ccc[c]: r[-1][1] = c
    else: r.append([c, c, ccc[c]])
print('// Combining classes of marks, which decide their order after a letter.\nstruct CpOrder { uint32_t lo, hi, order; };')
print('inline constexpr CpOrder kOrder[%d] = {\n%s\n};' % (len(r), rows(['{0x%x,0x%x,%d}' % tuple(x) for x in r], 8)))
print('}  // namespace mk')
