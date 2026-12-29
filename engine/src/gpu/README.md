# The graphics card

`--gpu on` (80% of what is free in its memory) or `--gpu GB`, with `--gpu-card NUMBER` for another than the best one; without it nothing changes.
`modelkaizo gpu [MODEL]` lists the cards, compares their products with those of the scalar kernels bit for bit, and measures them.

- `vk.h`: the part of Vulkan 1.1 we use, in our own words; `tests/check_vk.cpp` compares it with the official header. The driver's library is opened at run time.
- `product.comp`: matrix times vectors. `compile.sh` makes `words.inl` from it (glslang-tools, spirv-tools), which is what the engine is built with.
- `coded.comp`: the same for the layouts whose codes stand for sizes in a table (X1, X2, Y2, D3, Y3, N4, S4), and for K2 and K3.
- `expert.comp`, `expert.glsl`, `../gpu_products.cpp`: the products of a layer's experts, which are chosen on the card. `compile.sh` takes their codebooks from `iq_tables.h`.
- `../gpu_experts.cpp`, `look.comp`: experts that come and go. A table on the card says which ones are there; where one is missing the list stops, and the next goes on once it has been brought. `../gpu_moe.cpp`: that and the products as a whole pass wants them.
- `../gpu.cpp`: device, memory, one list of steps at a time. `../layers.cpp`, `on_card()`: the products of a layer. `../weight_store.cpp`, `fill_card()`: what lies there: the head, then layer after layer, whole ones only. The RAM they took goes to the experts.
- `../transformer_card.cpp`, `Carrier`: layers that the card has no room for lie in RAM and come to it for their turn, two at a time, over a queue that copies while the other one computes; between them the processor computes the rest. `WeightStore::shares()` decides how many, from what `Model::paces()` measures when the model is opened. None if the SSD holds up the pass anyway, if the driver cannot fetch from our RAM, or if it has no second queue. `Gpu::fetch()`, `await()`.
- `layers/`, `../gpu_layers.cpp`, `../transformer_card.cpp`: whole layers of the common transformer as one list: attention with or without a window, rotation, norms, gates, the feed-forward part, the logits; and experts, if the card has room for those of a pass and the model chooses them by a softmax alone, up to 8 of 256 (`gpu_experts.*`, `expert.comp`; long passes compute them on the processor unless all of them fit). The small model that guesses for Gemma 4 runs there too, if it looks through all words; what it needs of the attention memory of layers that are not there is copied for it. Not yet: experts beside a shared one or chosen with a bias, delta nets, Mamba-2, compressed attention, limited scores (Gemma 2); of such layers the products are computed there one by one. The conversation stays whole in RAM, so a card that fails takes nothing with it.

The numbers are those of `kernels_scalar.cpp`, for Qwen4 with the functions of `../card_math.h` (`MK_ISA=card` is exactly that on the processor), down to the last bit, on every card that rounds as Vulkan demands: integers, single additions and products in a fixed order, nothing fused.
So neither the number of tokens in a pass nor the share of the card changes anything that these kernels would not. `tests/tiny/on_card.py` checks that with every kind of model.

Without a card all this runs on Mesa's software driver (`apt install mesa-vulkan-drivers`, `--gpu on --gpu-card 0`), which says nothing about speed. A second driver finds other faults: SwiftShader comes with Chromium (`VK_DRIVER_FILES=.../vk_swiftshader_icd.json`).
