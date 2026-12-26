# tok/s with every matrix limited by its kernel AND by the RAM, for several kinds of weights: python3 tensors.py (10 s; needs only numpy).
# [M] measured on the cloud machine, [C] calculated elsewhere, [A] assumed. What it found is in ../own-format.md, "Speed by tensor".
import numpy as np, itertools
SPEED = {  # [M] G products/s of 4 threads from L2 at 1, 2, 3, 4, 6 inputs, by kind; widths 2048 / 512 / 256
 'avx2': { 'R2': ((68, 107, 129, 159, 194), (65, 104, 125, 154, 185), (64, 101, 122, 150, 180)), 'R3': ((73, 114, 140, 167, 199), (71, 111, 136, 164, 191), (68, 107, 131, 158, 182)), 'R4': ((73, 115, 138, 172, 199), (72, 113, 135, 163, 190), (69, 109, 128, 159, 184)), 'D3': ((52, 92, 124, 148, 187), (52, 94, 124, 147, 186), (51, 93, 122, 145, 183)), 'Y3': ((50, 87, 120, 145, 188), (51, 88, 122, 143, 183), (50, 87, 120, 140, 177)), 'K5': ((141, 214, 251, 282, 281), (147, 222, 255, 281, 278), (142, 213, 245, 277, 269)), 'K6': ((111, 171, 207, 233, 252), (125, 187, 213, 239, 252), (120, 181, 206, 234, 244)), 'N4': ((179, 248, 294, 303, 280), (182, 248, 293, 296, 273), (171, 237, 281, 286, 268)), 'B8': ((136, 202, 215, 211, 211), (133, 198, 210, 206, 199), (140, 202, 209, 216, 206))},
 'avxvnni': { 'R2': ((77, 133, 171, 194, 239), (75, 132, 167, 188, 230), (78, 127, 161, 181, 221)), 'R3': ((85, 141, 189, 199, 251), (82, 137, 183, 200, 245), (84, 130, 173, 190, 230)), 'R4': ((83, 141, 186, 201, 245), (81, 139, 179, 193, 240), (84, 132, 170, 186, 228)), 'D3': ((57, 105, 146, 167, 223), (57, 107, 148, 169, 222), (59, 104, 145, 166, 217)), 'Y3': ((51, 99, 137, 163, 216), (52, 104, 140, 162, 214), (55, 101, 136, 160, 210)), 'K5': ((151, 236, 297, 324, 342), (156, 255, 301, 332, 339), (156, 240, 286, 325, 325)), 'K6': ((121, 204, 257, 293, 320), (140, 231, 274, 311, 316), (138, 220, 269, 306, 302)), 'N4': ((194, 287, 344, 384, 337), (197, 292, 337, 383, 340), (192, 273, 324, 368, 335)), 'B8': ((279, 425, 487, 519, 398), (269, 433, 492, 527, 394), (281, 434, 494, 524, 382))},
 'avx512': { 'R2': ((295, 447, 507, 544, 541), (266, 401, 454, 490, 491), (241, 358, 404, 437, 474)), 'R3': ((218, 343, 424, 498, 547), (207, 324, 395, 466, 502), (190, 290, 351, 410, 450)), 'R4': ((225, 342, 422, 496, 545), (209, 321, 391, 456, 494), (194, 296, 356, 413, 458)), 'D3': ((137, 243, 327, 370, 406), (143, 245, 323, 381, 399), (139, 240, 319, 362, 393)), 'Y3': ((114, 204, 271, 332, 343), (114, 203, 273, 339, 338), (112, 199, 265, 327, 335)), 'K5': ((185, 294, 363, 408, 490), (188, 294, 364, 423, 480), (183, 288, 357, 406, 467)), 'K6': ((153, 241, 298, 340, 430), (161, 253, 308, 350, 429), (159, 249, 303, 345, 416)), 'N4': ((233, 409, 479, 546, 507), (248, 413, 487, 547, 501), (231, 390, 459, 521, 503)), 'B8': ((278, 453, 548, 574, 563), (263, 442, 540, 574, 559), (273, 462, 538, 564, 541))},
}
FROM_RAM = {'avx2': {'R2': (73, 111, 131, 164, 190), 'R3': (76, 120, 138, 170, 194), 'R4': (74, 117, 136, 157, 188), 'D3': (52, 90, 119, 143, 182), 'Y3': (50, 85, 115, 138, 179), 'K5': (101, 170, 209, 244, 238), 'K6': (86, 143, 177, 210, 214), 'N4': (129, 204, 256, 283, 260), 'B8': (70, 122, 149, 182, 185)}, 'avxvnni': {'R2': (87, 137, 166, 185, 243), 'R3': (88, 144, 178, 193, 248), 'R4': (78, 134, 167, 192, 227), 'D3': (59, 106, 140, 161, 216), 'Y3': (54, 100, 132, 155, 205), 'K5': (94, 169, 219, 253, 254), 'K6': (81, 149, 190, 228, 232), 'N4': (127, 222, 277, 320, 287), 'B8': (71, 133, 170, 205, 238)}, 'avx512': {'R2': (228, 378, 475, 525, 560), 'R3': (141, 247, 340, 416, 474), 'R4': (117, 214, 295, 356, 403), 'D3': (128, 234, 322, 352, 404), 'Y3': (117, 212, 271, 322, 350), 'K5': (132, 230, 319, 360, 373), 'K6': (109, 201, 268, 307, 320), 'N4': (167, 305, 408, 467, 451), 'B8': (88, 164, 231, 276, 331)}}  # [M] the same out of RAM, 2,048 inputs
NS = (1, 2, 3, 4, 6)
BITS = dict(D3=3.0625, Y3=3.4375, N4=4.3125, K5=5.625, K6=6.5625, B8=8.5, BF=16., R2=2.0625, R3=3.0625, R4=4.0625)
SPEED['avx2']['BF'] = SPEED['avxvnni']['BF'] = ((25, 45, 60, 70, 85),) * 3; SPEED['avx512']['BF'] = ((35, 65, 90, 110, 135),) * 3   # [A] from 123 / 209 at 60 inputs [M]; 110 MB, bound by the RAM
def bits(k, nc): return BITS[k] + (16 / nc if k[0] == 'R' else 0)
# fixed matrices of a pass, from model.mkp [M]: kind now, inputs, millions of weights
W = 2048
G = {'linear qkv_gate': ('K5', 2048, 30 * 12288 * W), 'linear ssm_out': ('B8', 4096, 30 * W * 4096), 'attention q': ('B8', 2048, 10 * 8192 * W), 'attention output': ('B8', 4096, 10 * W * 4096),
     'attention k, v; beta_alpha': ('B8', 2048, (20 * 512 + 30 * 64) * W), 'mixing down': ('B8', 8192, 80 * 272 * 8192 + 256 * 8192), 'mixing up': ('B8', 256, 81 * 8192 * 256),
     'shared gate, up': ('K5', 2048, 80 * 512 * W), 'shared down': ('K5', 512, 40 * W * 512), 'head': ('K6', 2048, 248320 * W),
     'routers, indexer, n-gram': ('BF', 2048, (40 * 256 + 10 * 640 + 8192 + 2048) * W)}
KEEP = 'routers, indexer, n-gram'
# squared error of 32-64 rows of today's matrices written anew [M], mean of 1-5 slices. Y3, N4, K5: an exact size for each 32; R: trellis with tables for Gaussian numbers, no feedback. K5 of what is K5 already: [A]
ERR = {'linear qkv_gate': dict(Y3=.0200, N4=.0067, K5=.0016, R2=.097, R3=.032, R4=.0138), 'linear ssm_out': dict(Y3=.0182, N4=.0062, K5=.0015, R2=.088, R3=.026, R4=.0087),
       'attention q': dict(Y3=.0228, N4=.0085, K5=.0021, R2=.122, R3=.051, R4=.0276), 'attention output': dict(Y3=.0181, N4=.0062, K5=.0015, R2=.088, R3=.027, R4=.0095),
       'attention k, v; beta_alpha': dict(Y3=.0240, N4=.0086, K5=.0021, R2=.131, R3=.059, R4=.0340), 'mixing down': dict(Y3=.0180, N4=.0062, K5=.0015, R2=.085, R3=.025, R4=.0077),
       'mixing up': dict(Y3=.0217, N4=.0077, K5=.0018, R2=.114, R3=.046, R4=.0242), 'shared gate, up': dict(Y3=.0202, N4=.0068, K5=.0016, R2=.098, R3=.033, R4=.0138),
       'shared down': dict(Y3=.0191, N4=.0063, K5=.0016, R2=.089, R3=.026, R4=.0080), 'head': dict(Y3=.0169, N4=.0057, K5=.0014, R2=.082, R3=.022, R4=.0063)}
def mb(g, k): _, nc, w = G[g]; return w * bits(k, nc) / 8e6
today = {g: v[0] for g, v in G.items()}

# --- one matrix: time of the kernel and time of the RAM, joined by a power mean (p = infinity: the larger of the two)
def fit():   # p and the RAM for each instruction set, on this machine
    o = {}
    for isa, T in FROM_RAM.items():
        best = (9,)
        for p in np.arange(1, 6, .25):
            for B in range(50, 110, 2):
                e = [np.log(((n / SPEED[isa][k][0][i]) ** p + (bits(k, W) / 8 / B) ** p) ** (-1 / p) * n / T[k][i]) for k in T for i, n in enumerate(NS)]; s = np.sqrt(np.mean(np.square(e)))
                if s < best[0]: best = (s, p, B)
        o[isa] = best
    return o
def rate(isa, k, nc, m): return np.interp(m, NS, SPEED[isa][k][0 if nc >= 2048 else 1 if nc == 512 else 2]) if m <= 6 else SPEED[isa][k][0 if nc >= 2048 else 1 if nc == 512 else 2][4] * (m / 6) ** .12
def ms(pc, isa, k, nc, w, m):   # w weights times m inputs
    c = w * m / 1e6 / (rate(isa, k, nc, m) * pc['cpu'][isa]); r = w * bits(k, nc) / 8e6 / pc['ram']; p = pc.get('p', 2.); return (c ** p + r ** p) ** (1 / p)

# --- machines: cpu = all cores against 4 threads of the cloud machine, by instruction set; ram and ssd GB/s; stall = share of the reading time that is waited
# The cloud machine measured: 3.6 GHz, 2.0 products of ymm and 1.97 of zmm per clock on each of the 4 threads at once, so a thread is a whole core here, not half of one [M].
def pc(cpu, z, ram, ssd, stall, rest): return dict(cpu=dict(avx2=cpu, avxvnni=cpu, avx512=cpu * z), ram=ram, ssd=ssd, stall=stall, rest=rest)
M = {'cloud': dict(mid=pc(1, 1, 50, 2.7, .32, 1), low=pc(.9, 1, 42, 2.0, .32, .9), high=pc(1, 1, 60, 3.4, .32, 1)),
     # 8 cores: 5.0 GHz -> 2.8; low 4.5 GHz and 10% less per clock; high 5.3 GHz and more units. AVX-512: Zen 4 has half the units (.55), Zen 5 all (1) [A]
     'PC a': dict(mid=pc(2.8, .75, 75, 5.25, .32, 2.2), low=pc(2.25, .55, 62, 4.5, .5, 1.6), high=pc(3.5, 1, 80, 5.6, .22, 2.8)),
     # 6 cores: 4.2 GHz -> 1.75; AVX-512 with DDR4 is Rocket Lake: one unit of 512 bits (.55)
     'PC b': dict(mid=pc(1.75, .6, 43, 2.6, .32, 1.5), low=pc(1.4, .5, 37, 2.2, .5, 1.2), high=pc(2.1, 1, 46, 2.8, .22, 1.8))}

# --- a pass
U = np.array([320, 508, 664, 779, 901, 996, 1099, 1179.])                       # different experts of n tokens [M]
READ = {'text': (50, 101, 142, 178, 212, 247), 'code': (106, 207, 298, 369, 435, 500)}   # MB from the SSD [M]
MISS = {'text': ((1, 1.217, 1.42, 1.55), (1, .75, .545, .436)), 'code': ((1, 1.217, 1.42, 1.55), (1, .84, .678, .583))}   # experts read, by the number held against today [C, cand.py]
EXP = {'today': ((('D3', 1.), ('D3', 1.), ('Y3', .6), ('N4', .4))), 'R3 R3 R3': (('R3', 1.), ('R3', 1.), ('R3', 1.)), 'R3 R3 R4': (('R3', 1.), ('R3', 1.), ('R4', 1.)), 'R2 R2 R3': (('R2', 1.), ('R2', 1.), ('R3', 1.))}
WIDE = (2048, 2048, 512, 512); MW = 2 ** 20
def ebytes(e): return sum(f * MW * bits(k, nc) / 8e6 for (k, f), nc in zip(EXP[e], WIDE))
def fixed_mb(F): return sum(mb(g, k) for g, k in F.items())
def fixed_ms(P, isa, F, n): return sum(ms(P, isa, k, G[g][1], G[g][2], n) for g, k in F.items())
def expert_ms(P, isa, e, n):
    u = U[n - 1] if n <= 8 else U[7] + 75 * (n - 8); return sum(ms(P, isa, k, nc, u * f * MW, 8 * 40 * n / u) for (k, f), nc in zip(EXP[e], WIDE))
def rest_ms(P, isa, n): a, b = (17.5, 1.5) if isa == 'avx512' else (15.5, 2.3); return (a + b * (n - 1)) / P['rest']   # everything that is no matrix, threads that wait for each other among it [M, cloud]
def reads(F, e, n, what):
    size = ebytes(e) / ebytes('today'); held = (2409 + fixed_mb(today) - fixed_mb(F)) / 2409 / size; x, y = MISS[what]; miss = np.interp(held, x, y) if held < x[-1] else max(.2, y[-1] - (held - x[-1]) * .7)
    if held < 1: miss = 1 + (1 - held) * (1.2 if what == 'text' else .75)
    r = READ[what]; return (r[n - 1] if n <= 6 else r[5] + (n - 6) * (r[5] - r[4])) * miss * size
def wait_ms(P, F, e, n, what): return P['stall'] * reads(F, e, n, what) / P['ssd']
def pass_ms(P, isa, F, e, n, what): return fixed_ms(P, isa, F, n) + expert_ms(P, isa, e, n) + rest_ms(P, isa, n) + wait_ms(P, F, e, n, what)

# --- tokens kept: guesses with a known chance, made while they pay (the engine's rule). text: 330 recorded places; code: a mixture made to be right in .78 of the cases [A]
POOL = {'text': ((.13, 47), (.20, 44), (.29, 38), (.54, 57), (.52, 42), (.78, 27), (.68, 28), (.91, 139)), 'code': ((.13, 8), (.25, 9), (.40, 11), (.55, 13), (.70, 16), (.82, 18), (.90, 25), (.97, 75))}
rng = np.random.default_rng(3); N, MOST = 6000, 14
DRAW = {w: (lambda q, c: (lambda i: (q[i], rng.random((N, MOST)) < q[i]))(rng.choice(len(c), (N, MOST), p=c / c.sum())))(*np.array(p).T) for w, p in POOL.items()}
def speed(P, isa, F, e, what):
    T = np.array([pass_ms(P, isa, F, e, n, what) for n in range(1, MOST + 2)]); d = 101 * mb('head', F['head']) / mb('head', 'K6') / P['ram'] + 1.8 / P['rest']   # ms of a guess
    q, ok = DRAW[what]; lam = T[0]
    more = T[1:] - T[:-1]; S = np.concatenate([np.ones((N, 1)), np.cumprod(q, 1)], 1)
    for _ in range(12):
        go = (S[:, :-1] * np.average([a for a, _ in POOL[what]], weights=[b for _, b in POOL[what]]) * lam > d) & (np.maximum(0, S[:, :-1] * lam * q.max() - more) > d)   # worth making
        stay = go & (S[:, 1:] * lam > more); n = np.cumprod(stay, 1).sum(1); made = np.minimum(n + 1, MOST) * go[np.arange(N), np.minimum(n, MOST - 1)] + n * ~go[np.arange(N), np.minimum(n, MOST - 1)]
        kept = 1 + (np.cumprod(ok, 1) * (np.arange(MOST) < n[:, None])).sum(1); lam = (T[n] + made * d).sum() / kept.sum()
    return 1000 / lam, kept.mean(), 1 + n.mean()

# --- the kind of each matrix that is fastest over both instruction sets and both PCs at a given size
CASES = [(M[m]['mid'], i) for m in ('PC a', 'PC b') for i in ('avx2', 'avx512')]
def choose(target, kinds):
    gs = [g for g in G if g != KEEP]; t = np.array([[np.mean([ms(P, i, k, G[g][1], G[g][2], n) for P, i in CASES for n in (2, 4)]) for k in kinds] for g in gs]); b = np.array([[mb(g, k) for k in kinds] for g in gs]); e = np.array([[ERR[g][k] * G[g][2] for k in kinds] for g in gs])
    I = np.array(list(itertools.product(range(len(kinds)), repeat=len(gs))), np.int8); r = np.arange(len(gs)); size = b[r, I].sum(1) + mb(KEEP, 'BF'); ok = (size <= target * 1.01) & (size >= target * .985)
    if not ok.any(): ok = size <= size.min() * 1.001
    I = I[ok]; tt = t[r, I].sum(1); ee = e[r, I].sum(1); near = tt <= tt.min() * 1.01; j = np.flatnonzero(near)[ee[near].argmin()]   # within 1% of the fastest the most exact
    return {**{g: kinds[x] for g, x in zip(gs, I[j])}, KEEP: 'BF'}
def error(F): w = sum(G[g][2] for g in F if g != KEEP); return sum(ERR[g].get(k, {'K6': .0004, 'B8': .00004}.get(k, 0)) * G[g][2] for g, k in F.items() if g != KEEP) / w
def show(F):
    o = {}
    for g, k in F.items(): o.setdefault(k, []).append(g)
    return '; '.join(f'{k}: {", ".join(v)}' for k, v in o.items())
def every(k): return {g: 'BF' if g == KEEP else k for g in G}

if __name__ == '__main__':
    print('kernel and RAM joined, fitted to the kernels alone (spread, p, GB/s):', {k: tuple(round(float(x), 2) for x in v) for k, v in fit().items()})
    print(f'\nfixed MB {fixed_mb(today):.0f}, expert today {ebytes("today"):.3f} MB, R3 R3 R4 {ebytes("R3 R3 R4") / ebytes("today") - 1:+.1%}')
    C = M['cloud']['mid']; print('\n## the cloud machine again: ms of a pass without the SSD at 1-4 tokens, model | split of the engine [M]')
    SPLIT = dict(avx512=((70.3, 81.3, 90.2, 98.6), (77.9, 93.9, 97.9, 104.8)), avx2=((80.9, 97.7, 117.3, 136.7), (87.0, 99.0, 123.9, 151.9)))
    for i in SPLIT: print(i, *(f'{fixed_ms(C, i, today, n) + expert_ms(C, i, "today", n) + rest_ms(C, i, n):.0f}' for n in (1, 2, 3, 4)), '|', *(f'{a:.0f}-{b:.0f}' for a, b in zip(*SPLIT[i])))
    SEEN = dict(avx512=('13-15', '18-21'), avxvnni=('14.5', '16.2'), avx2=('10.2-13.4', '10.8-15.9'))
    for i in SEEN: print(i, *(f'{w}: {speed(C, i, today, "today", w)[0]:.1f} model, {s} measured, kept {speed(C, i, today, "today", w)[1]:.2f} of {speed(C, i, today, "today", w)[2]:.2f};' for w, s in zip(('text', 'code'), SEEN[i])))
    print('passes of f.*.text / f.*.code [M]: kept and tokens checked by the engine, model of the pass + guesses -> tok/s | measured')
    for i, w, kept, n, made, seen in (('avx512', 'text', 1.43, 2.07, 1.76, 14.67), ('avx512', 'code', 2.70, 3.59, 2.97, 17.91), ('avxvnni', 'text', 1.55, 2.2, 1.94, 14.47), ('avxvnni', 'code', 2.81, 3.58, 2.89, 16.16), ('avx2', 'text', 1.55, 2.19, 1.89, 13.58), ('avx2', 'code', 2.81, 3.56, 2.92, 15.48)):
        t = np.interp(n, (1, 2, 3, 4), [pass_ms(C, i, today, 'today', x, w) for x in (1, 2, 3, 4)]) + made * (101 / 50 + 1.8); print(f'  {i} {w}: {1000 * kept / t:.1f} | {seen}')
    S = [('today', today, 'today')]
    S.append(('stage 1: 1,400 MB', choose(1400, ('N4', 'K5')), 'today')); S.append(('stage 1b: all N4', every('N4'), 'today'))
    S += [('stage 2: R4 + R3 R3 R3', every('R4'), 'R3 R3 R3'), ('stage 2: R3 + R3 R3 R3', every('R3'), 'R3 R3 R3'), ('stage 2 with N4 fixed', every('N4'), 'R3 R3 R3')]
    for t in (1500, 1300, 1100): S.append((f'R3 R3 R4, {t:,} MB', choose(t, ('N4', 'K5', 'Y3', 'R4')), 'R3 R3 R4'))
    S.append(('experts R2 R2 R3, all N4', every('N4'), 'R2 R2 R3'))
    print('\n## 1. tok/s, text / code, (low-high)')
    for m in M:
        for i in ('avx2', 'avxvnni', 'avx512'):
            for name, F, e in S:
                o = [[speed(M[m][c], i, F, e, w)[0] for w in ('text', 'code')] for c in ('mid', 'low', 'high')]; print(f'{m} {i:8s} {name:26s} {fixed_mb(F):5.0f} MB, error {error(F):.4f} | {o[0][0]:4.0f} ({o[1][0]:.0f}-{o[2][0]:.0f}) / {o[0][1]:3.0f} ({o[1][1]:.0f}-{o[2][1]:.0f})')
    print(); [print(n, '|', show(F)) for n, F, _ in S]
    print('\n## 2. ms of a pass of 1 / 3 tokens; mean over the kinds of text')
    for g in G:
        if g == KEEP: continue
        print(f'{g}: now {G[g][0]}, MB', {k: round(mb(g, k)) for k in dict.fromkeys((G[g][0], 'K5', 'N4', 'Y3', 'R4', 'R3', 'R2'))})
        for m in ('PC a', 'PC b'):
            for i in ('avx2', 'avx512'): print(f'   {m} {i:7s}', *(f'{k} {ms(M[m]["mid"], i, k, G[g][1], G[g][2], 1):.2f}/{ms(M[m]["mid"], i, k, G[g][1], G[g][2], 3):.2f}' for k in dict.fromkeys((G[g][0], 'K5', 'N4', 'Y3', 'R4', 'R3', 'R2'))))
    print('\nexperts, passes of 1 / 3 tokens')
    for m in M:
        for i in ('avx2', 'avxvnni', 'avx512'): print(f'   {m} {i:7s}', *(f'{e}: {expert_ms(M[m]["mid"], i, e, 1):.1f}/{expert_ms(M[m]["mid"], i, e, 3):.1f}' for e in EXP))
    print('\n## 3. how much faster R3 and R4 must become on 256 bits (text / code)')
    def gain(P, i, x, a, b, w):   # tok/s of a with R kernels x times as fast, against b with the same kernels
        keep = {k: SPEED[i][k] for k in ('R3', 'R4')}; SPEED[i].update({k: tuple(tuple(v * x for v in r) for r in keep[k]) for k in keep}); o = speed(P, i, *a, w)[0] / speed(P, i, *b, w)[0] - 1; SPEED[i].update(keep); return o
    N4 = every('N4'); PAIRS = {'R4 fixed against N4 fixed, experts R3': ((every('R4'), 'R3 R3 R3'), (N4, 'R3 R3 R3')), 'experts R3 R3 R3 against today, N4 fixed': ((N4, 'R3 R3 R3'), (N4, 'today')), 'experts R3 R3 R4 against today, N4 fixed': ((N4, 'R3 R3 R4'), (N4, 'today')), 'all own (R4, R3 R3 R3) against N4 + today': ((every('R4'), 'R3 R3 R3'), (N4, 'today'))}
    for name, (a, b) in PAIRS.items():
        print(name)
        for m in M:
            for i in ('avx2', 'avxvnni'): print(f'   {m} {i:7s}', ' | '.join(f'x{x}: ' + ' / '.join(f'{gain(M[m]["mid"], i, x, a, b, w):+.0%}' for w in ('text', 'code')) for x in (1, 1.25, 1.5, 1.75, 2, 3, 100)))
    print('\n## what the assumptions do: PC a / PC b, AVX2, code, today -> N4 + today -> R4 + R3 R3 R3')
    for name, ch in {'as above': {}, 'larger of the two times, not joined': dict(p=50.), 'cpu -20%': dict(cpu=dict(avx2=.8)), 'cpu +25%': dict(cpu=dict(avx2=1.25)), 'RAM -15%': dict(ram=.85), 'stall .5': dict(stall=.5), 'stall .2': dict(stall=.2), 'rest as on the cloud machine': dict(rest=1.)}.items():
        o = []
        for m in ('PC a', 'PC b'):
            P = dict(M[m]['mid']); P.update({k: v for k, v in ch.items() if k in ('p', 'stall', 'rest')}); P['ram'] *= ch.get('ram', 1); P['cpu'] = {k: v * ch.get('cpu', {}).get('avx2', 1) for k, v in P['cpu'].items()}
            o.append(' -> '.join(f'{speed(P, "avx2", F, e, "code")[0]:.0f}' for F, e in ((today, 'today'), (N4, 'today'), (every('R4'), 'R3 R3 R3'))))
        print(f'   {name:38s}', ' / '.join(o))
