# More tokens per pass with exactly the same distribution: handover of "acceptance" (2026-12-26, 09:25)

**State:** no engine change, no commit (`acceptance.patch` is empty on purpose). I got neither a build nor a run of the model: both waited behind the published server from 09:05 on. All numbers come from two small recordings of earlier helpers and are hints. Tools and recordings: folder `acceptance/`.
**Aim:** more printed tokens per pass at the same output distribution (temperature 0: same tokens). Commit only what gains more than 3%. Text now 1.4-1.8 tokens per pass, code 3-4.

## Read in the code (68898f6)
- A guess is drawn, not simply the likeliest token: `decode.cpp` adds the same noise (Gumbel, fixed by seed, position and token) to the guess's logits as the real token will get. Top-k and top-p are applied to guess and truth alike (`draw`). The engine has no penalties.
- Nothing is drawn from a remainder after a wrong guess. The real token is always the winner of the main model's own distribution plus noise, so guesses cannot change it, and the text for a seed does not depend on the number of guesses. To be exact, `draw` must hit the right shares; an earlier helper's `drawtest2.cpp` checks that. **My chi-square test on a tiny model was not written.**
- "A learned table" as a source of guesses does not exist in this commit: only the look-ahead block, copying (`Echo`) and learned hit rates per confidence class.
- **Input of the look-ahead block:** same as in llama.cpp (`qwen4exp.cpp`, `graph_mtp`), compared by reading: first guess from the main model's true streams, later ones from the block's own streams after its layer; accepted tokens enter its attention memory with true streams. Nothing stale found. Only approximation: `quick_head` looks at 65,536 of 248,320 tokens, candidates found by the top two bits. What that costs is unmeasured; `rec.cpp` records it.

## Calculated from the recordings (temperature 1, top-k 20, top-p 0.95)
**1. The rule is close to the best possible** (`one.py`; 390 / 356 guesses whose earlier guesses were right)

| | shared noise (engine, expected) | overlap = limit for this guess distribution | sharper guess (temperature 0.7) |
|---|---|---|---|
| Japanese | 0.434 | 0.446 | 0.437 |
| code | 0.777 | 0.781 | 0.782 |

At most +1.2 / +0.4 points. The best token of the main model has a mean share of 0.78 / 0.93, so what is missing is knowledge in the guess, not a better rule.

**2. Other rules** (`laws.py`, exact enumeration on random trees of 3 tokens; says nothing about real gains)
- Token-by-token with maximal coupling, and block verification: exact (error 3e-16).
- Maximal coupling is **wrong** if a guess is dropped after its token was seen (error up to 0.21). The engine does just that (`sure * c * lambda <= extra`), which only shared noise allows. A switch would mean deciding before the draw, and the text for a seed would depend on timing.
- Gain of block verification on real chains: **not measured**; `chains.py` is meant to do it.

**3. Later guesses** (`stale.py`, one text prompt, 181 positions): overlap at depth 2 is 0.545; at the same places a first guess with true streams reaches 0.674 (+0.129 +- 0.027), at depth 3 +0.145 +- 0.041. The price of guessing further ahead, not a fault; true streams exist only after the pass.

**4. How many guesses** (`policy.py`, same recording, 173 overlapping chains, so the errors are really larger; pass 66 + 11.3 n ms, guess 3.5 ms; n = tokens in the pass)

| rule | speed |
|---|---|
| engine: learned classes, stops at the first guess that does not pay | 0 |
| same chances, optimal stopping | +0.4% (+0.6% with 90 + 20 n ms, my assumption for 5GB) |
| share taken as it is, without learning | -7% |
| logistic on share / with depth, entropy, worst earlier share | -2.9% / 0.0%, fitted on the same data |
| knowing beforehand which guesses are right (bound) | +21.5% |

So optimal stopping alone will not reach 3%.

## Half done
- `rec.cpp`, `build.sh` (**never compiled**): passes with D guesses, keeps what is right; stores for each guess the quick and the exact 32 best, and the true 24 best of every row, also behind a wrong guess (needed for block verification). About 6KB per pass at D = 8.
- `chains.py` (**never run on data**): matches under the three rules, block verification, loss through `quick_head`. `policy.py` ran only through the adapter `old.py`.

## Next steps
1. Build, try `rec` on a tiny model with a look-ahead block, then record at temperature 1: two Japanese texts (D = 6), code (D = 8), a rewrite of a file; one code run at 0.
2. `chains.py`: block verification. Below 3% drop it, as it costs repeatable text.
3. **New idea, untested:** rows computed behind a wrong guess are the main model's view of the very positions the next pass guesses first. Mix that row with the look-ahead block's distribution for the first guess. Free, and the recordings hold what is needed. Only useful after passes with a guess behind the wrong one.
4. Copying: mix the copied token into the guess distribution by match length and agreement of several places, instead of choosing one source (counts in `guesses.md`).
5. Exactness test: (a) same seed, temperature 1, with and without guesses gives equal tokens on a tiny model; (b) chi-square of `draw`. Both together prove it.

## Commands
```
cd acceptance; P=python-with-numpy
./run.sh $P one.py gum-ja.bin gum-code.bin;  ./run.sh $P stale.py t1.1.bin;  ./run.sh $P laws.py
./run.sh $P policy.py 66 11.3 3.5 t1.1.bin          # A B G FILES; new recordings work the same way
cmake -S ENGINE -B ENGINE/build && cmake --build ENGINE/build --target mk; mkdir -p rec; ./build.sh ENGINE    # ENGINE = absolute path
rec/rec MODEL IDS OUT.bin 155 1 8 5                  # seconds in all, temperature, guesses, RAM in GB
```
Origin: `gum-*.bin` from `$S/gum`, `t1.1.bin` from `$S/guesses/rec`; token numbers and logits of generated text.

## Fault found elsewhere
`handover/guesses.patch` holds the prompts `a1.txt` and `s1.txt` as token numbers. They were made from recorded web pages (`h2/w.txt`, `h2/r3.txt`) and can be turned back into text. The rules forbid that in a public repository: take both out before the patch is published. I did not change the file and did not copy the prompts.
