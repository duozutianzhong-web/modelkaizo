"|string" in a story: `string.ids` are the 1805 token ids of the conversation (layout, tools, question, a refused search, the story so far); the next token
is the place. At temperature 0 the 4-bit model writes token 34856, "|string", there; its share is 12 to 14 % at temperature 1. See it with
`modelkaizo eval MODEL --ids string.ids --ctx 8192 --gen 8`. `stories.txt`: the 20 questions, each asked in a new conversation, thinking off, notes on and
web search off. At temperature 0 the first of them gave "|string", and six others of the first 19 had an English or Chinese word in them.
