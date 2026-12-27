# The graphics card

`--gpu on` (80% of what is free in its memory) or `--gpu GB`, with `--gpu-card NUMBER` for another than the best one; without it nothing changes.
`modelkaizo gpu [MODEL]` lists the cards, compares their products with those of the scalar kernels bit for bit, and measures them.

- `vk.h`: the part of Vulkan 1.1 we use, in our own words; `tests/check_vk.cpp` compares it with the official header. The driver's library is opened at run time.
- `product.comp`: matrix times vectors. `compile.sh` makes `words.inl` from it (glslang-tools, spirv-tools), which is what the engine is built with.
- `layer.comp`: what a layer computes between its products, one step per value of `OP`. Quotients and roots are finished with integers, as Vulkan leaves their last bits open; exp and log are our own (`../card_math.h` has the same for the processor).
- `../qwen4_card.cpp`: Qwen4's layers. A linear layer is one list of steps with one wait: mixes, delta net, router, shared expert. An attention layer takes two, as its memory stays in RAM and on the SSD. The state of the linear layers stays on the card and comes back to be saved; the streams go there and back with each layer.
- `CardExperts` in `../layers.cpp`: the experts that are on the card, one list of steps for a layer, while the processor computes the others. It also chooses them, and adds up all results in the order of their numbers, so the split changes nothing as long as both compute alike (`MK_ISA=card`). The other instruction sets round differently from the card; with them it matters a little which expert is where.
- `../weight_store.cpp`, `open_card()`, `offer()` and `exchange()`: what the layers leave of the card's memory has places for experts. Each expert is there or in RAM, not in both. Free places take what was just computed from RAM; after that the most used ones in RAM and the least used ones there change places, at most eight after a token. So both together read as little from the SSD as the same number of places in RAM: 250 tokens, 1,919 places there and 3,392 in RAM, 30.8 MB per token for text and 27.7 for code; 5,256 in RAM alone 30.9 and 27.8; 1,850 in RAM (`--ram 5` without a card) 70.7 and 56.3.
- `../gpu.cpp`: device, memory, one list of steps at a time. `../layers.cpp`, `on_card()`: the products of a layer. `../weight_store.cpp`, `fill_card()`: what lies there: the head, then layer after layer, whole ones only. The RAM they took goes to the experts.

Distance to the `exact` kernels for the standard model, 96 tokens of one text, mean KL: AVX-512 0.028, card 0.031, AVX2 0.034.

Room for two conversations is set aside before the matrices are placed. Models other than Qwen4 only have their products made there.

The numbers are those of `kernels_scalar.cpp`, for Qwen4 with the functions of `card_math.h` (`MK_ISA=card` is exactly that on the processor), down to the last bit, on every card that rounds as Vulkan demands: integers, single additions and products in a fixed order, nothing fused.
So neither the number of tokens in a pass nor the share of the card changes anything that these kernels would not. Only numbers below 1e-38 may count as zero on one card and not on another. `tests/tiny/on_card.py` checks that with every kind of model.

Without a card all this runs on Mesa's software driver (`apt install mesa-vulkan-drivers`, `--gpu on --gpu-card 0`), which says nothing about speed. A second driver finds other faults: SwiftShader comes with Chromium (`VK_DRIVER_FILES=.../vk_swiftshader_icd.json`).
