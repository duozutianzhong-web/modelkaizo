# Distance from the original

Reference: the original Qwen4-35B-A3B with the public rank-2 change, float32, read layer by layer. The file in use ("today") is the measure: a new format counts only if it is as near or nearer in every kind of text. All outside the original's 64 most likely tokens counts as one event, so KL and TV are lower bounds.

## All 40 layers with our own experts [C from M]

The errors of the experts were measured on layers 5 (.484 of today's) and 20 (.710), put between them by interpolation and kept at .710 after layer 20. The fixed matrices are real, in ggml's 4 and 5 bit kinds as a stand-in for ours. Distance against today, TV / KL, 1 = today:

| Fixed matrices | saved | Japanese chat | Japanese prose | by people | Python (8 blocks) |
|---|---|---|---|---|---|
| as today | 0 | .90 / .79 | .88 / .77 | .90 / .82 | .88 / .77 |
| head, qkv, attn_q 4 bits, ssm_out 5 | 445 MB | .95 / .93 | .95 / .92 | 1.00 / 1.02 | .93 / .90 |
| head, attn_q, hc_*, qkv 4 bits | 535 MB | 1.00 / 1.03 | .98 / .97 | **1.06 / 1.20** | 1.01 / 1.08 |
| all of them small | 833 MB | 1.18 / 1.45 | 1.22 / 1.48 | 1.23 / 1.54 | 1.33 / 1.80 |

- **Leave hc_\* alone**, and attn_output, attn_k, attn_v and the shared expert: they cost more distance than their bytes are worth. First to shrink: head and attn_q.
- Today's file through the same way is at .99 to 1.00 of the engine's own TV: the engine's arithmetic adds nothing that shows.

## Code documents [M]

`code_distance.py` compares any pack with the original on the 16 documents of COMPUTE's list (`engine/tests/code_documents.json`); `code_original.npz` holds the original's figures, token ids mixed so that the texts cannot be read from it. Loss on the word that really follows, nats per word, original minus today's file:

| Documents | difference | original loses more in | KL of today from the original |
|---|---|---|---|
| 8 not picked by results | +.0083 +- .0073 | 5 of 8 | .0378 |
| 4 worst for our experts | +.0245 +- .0148 | 3 of 4 | .0541 |
| 4 best | +.0080 +- .0070 | 3 of 4 | .0446 |
| all 16 | +.0122 +- .0054 | 11 of 16 | .0436 |

So the original does not do better than today's file on the real next word of code; it tends to do worse. A small loss there against today is therefore no sign of being farther from the original. The eight unpicked documents alone do not prove it (1.1 standard errors). What decides is KL and TV of the pack itself.

## 36 more documents [M]

Parts of the same `test.txt`, taken by number from 112 on, 400 tokens each (three English parts were shorter and left out); `more_original.npz`. Nats per word:

| Kind | documents | original minus today, on the real next word | original loses more in | KL of today from the original | KL of bf16 arithmetic |
|---|---|---|---|---|---|
| code | 12 | +.0071 +- .0055 | 8 | .0389 +- .0056 | .0054 |
| Japanese | 8 | +.0650 +- .0116 | 8 | .1143 +- .0073 | .0260 |
| English | 8 | +.0275 +- .0101 | 6 | .0708 +- .0061 | .0177 |
| chat | 8 | +.0249 +- .0045 | 8 | .0650 +- .0029 | .0159 |

With the eight above, code has 20 documents not picked by results: +.0076 +- .0043, the original loses more in 13.

**The loss on the real next word does not measure the distance from the original**: today's file, whose experts are rounded, guesses the real next word of these texts better than the original does, in every kind. The likely reason, not shown: the original is too sure of itself on such texts, and rounding makes it less so. So a pack is judged by KL and TV only.
