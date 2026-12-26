# More tokens per pass: handover (2026-12-26)

**State:** no engine change, nothing committed, no speed measured. Most of the time went into waiting for the machine. One recording exists (181 positions, one Japanese text prompt, temperature 1), so every number below is a hint, not a result. `guesses.patch` holds only tools (folder `guesses-tools/`), based on b489277.
Read `research-decoding.md` as well: it covers the cost side, and its cost curve idea was waiting for these recordings.

## How it works today (`decode.cpp`, `qwen4_ahead.cpp`, `quick_head` in `layers.cpp`)
- A guess is added while (chance that all so far are right) x (time per token) > cost of a further token. That cost is the slope of a fading least-squares fit over the latest passes.
- The chance comes from bins of the guessed token's share, starting from `min(share, 0.97)` with a weight of 3 and then learned.
- Copying: the latest place of the last 8 tokens, else of the last 3. Its chance comes from the match length only. Once copying has begun, the look-ahead block cannot take over again in that pass.
- `chat.cpp` makes a new `Decoder` for every reply, so everything learned starts again each time. The chat's default is temperature 1, top_k 20, top_p 0.95: **that is the case to optimise, not greedy.**

## Measured
**1. Look-ahead block** (prompt t1 = `ad/prompts.txt` line 5, temperature 1, 5GB). "Reached" = all guesses before it were right.

| depth | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|
| reached | 180 | 104 | 55 | 32 | 23 | 14 | 9 |
| right | 0.58 | 0.53 | 0.58 | 0.72 | 0.61 | 0.64 | 0.56 |

No decline with depth is visible; the counts from depth 4 on are too small to say more.

| share of the guess | 0-.2 | .2-.4 | .4-.6 | .6-.8 | .8-.9 | .9-.95 | .95-.98 | .98-1 |
|---|---|---|---|---|---|---|---|---|
| right | .13 | .20 | .29 | .54 | .52 | .78 | .68 | .91 |
| count | 47 | 44 | 38 | 57 | 42 | 27 | 28 | 139 |

The share is **overconfident**. Log loss, tested on left-out blocks: share as it is 0.574, `sigmoid(0.5 * logit(share) - 0.62)` 0.499.

**2. Copying** (offline, by length of the longest match and by what its earlier places say comes next; right / count)

| longest match | text: one place | text: 2 agree | text: 3+ agree | text: 3+ disagree | answers: one place | answers: 2 agree | answers: 3+ agree |
|---|---|---|---|---|---|---|---|
| 1 | .22 / 813 | .44 / 103 | .78 / 55 | .14 / 1355 | .39 / 218 | .52 / 48 | .88 / 32 |
| 2 | .34 / 481 | .69 / 59 | .90 / 63 | .22 / 176 | .46 / 183 | .81 / 31 | .79 / 28 |
| 3 | .41 / 231 | .75 / 28 | .81 / 32 | .38 / 55 | .47 / 131 | .92 / 24 | 1.0 / 32 |
| 4 | .49 / 120 | .71 / 14 | .86 / 7 | .10 / 40 | .44 / 81 | .86 / 29 | .91 / 23 |

Agreement between places tells far more than length does: today's rule sees .43-.48 for lengths 3 to 5, whatever the places say.
Caveats: text = `ad/gen_ids.txt`, 8388 tokens, temperature 1. Answers = development chats turned back into tokens from their text, some questions asked several times. Both contain a reply that repeats itself endlessly, so ignore match lengths of 12 and more.
**Not known: how many of these tokens the look-ahead block gets right anyway.** Only the rest is a gain, plus about 4 ms per guess not computed (figure from `research-decoding.md`).

## Failed
- **Judging a guess by its lead over the runner-up after the position's noise is added.** I expected it to beat the share above temperature 0. It is worse (AUC 0.784 against 0.843), and adding it, or the depth, to the share gains nothing (log loss 0.500 and 0.500 against 0.499). One prompt only, but there is no sign in its favour.
- Eight of nine recordings never ran. The first ended at 181 of 220 positions: the container's memory limit killed it (`dmesg`), not an error of the tool. On the shared machine a 5GB run next to builds is at risk.

## Not usable
- Times in the recording (guess 12.6 ms, pass of nine tokens 607 ms, 283 MB): builds ran at the same time, and such passes are not normal use.
- `steps` (log of real passes) was never built or run. `build.sh` was not run as a whole: its patching step works on b489277, and `rec.cpp` compiled on 9aa5204.

## Next steps, in this order
1. Record the rest: c1 (code), a1 (answer from search results), c2 (rewrite of a file), s1 (summary), t2, e1 at temperature 1; t1, c1, a1 at 0. About 2 minutes each at 220 positions.
2. Run `steps` undisturbed, 3 times per prompt: cost of a pass by its length and by MB read. `research-decoding.md` puts a further token at 11 ms, but between 5 and 24 ms, and everything else depends on it.
3. Calibration: check the formula above on the other prompts and at temperature 0. If it holds, use it as the starting value in `chance()`, or keep what was learned across replies. Small change; the gain is unmeasured and limited to the start of a reply, as the bins learn by themselves.
4. Copying: keep the latest 3-4 places per hash instead of one, start at 2 tokens, and take the chance from length and agreement. Constant memory and time. First count offline, on a1, c2 and s1, how many hits the look-ahead block misses.
5. Both sources together: let the block continue behind copied tokens, and raise the chance where both name the same token.
6. Not begun: overlap of look-ahead and other work, early reads for guesses, simulating the expert cache (the recordings contain every expert id for that).

Expect little on ordinary text: `research-decoding.md` finds nothing above a few percent there, and nothing here contradicts it.

## Commands
```
git apply guesses.patch; cd guesses-tools                       # S = scratchpad
./build.sh ../engine/src ../build/libmk.a                       # builds rec and steps
mkdir -p rec; ./rec MODEL prompts/c1.txt rec/c1.1.bin 220 1 8 5   # IDS OUT POSITIONS TEMPERATURE DEPTH RAM; about 4.5KB a position
./steps eval MODEL --ids prompts/c1.txt --gen 200 --ram 5 --temp 1 2>steps.txt
$S/ref/venv/bin/python $PWD/an1.py c1.1                         # right by depth, share and lead (numpy; give the full path)
$S/ref/venv/bin/python $PWD/an2.py c1.1                         # calibration and combinations
```
`echo.py` needs `$S/ad/gen_ids.txt` and the chat folders of the old machine. The recording is `$S/guesses/rec/t1.1.bin` (800KB), not in the patch.
