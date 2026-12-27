# The graphics card

`--gpu on` (80% of what is free in its memory) or `--gpu GB`, with `--gpu-card NUMBER` for another than the best one; without it nothing changes.
`modelkaizo gpu [MODEL]` lists the cards, compares their products with those of the scalar kernels bit for bit, and measures them.

- `vk.h`: the part of Vulkan 1.1 we use, in our own words; `tests/check_vk.cpp` compares it with the official header. The driver's library is opened at run time.
- `product.comp`: matrix times vectors. `compile.sh` makes `words.inl` from it (glslang-tools, spirv-tools), which is what the engine is built with.
- `layer.comp`: what a layer computes between its products, one step per value of `OP`. Quotients and roots are finished with integers, as Vulkan leaves their last bits open; exp and log are our own (`../card_math.h` has the same for the processor).
- `../qwen4_card.cpp`: Qwen4's layers. A linear layer is one list of steps with one wait: mixes, delta net, router, shared expert. An attention layer takes two, as its memory stays in RAM and on the SSD. The experts are the processor's. The state of the linear layers stays on the card and comes back to be saved; the streams go there and back with each layer.
- `../gpu.cpp`: device, memory, one list of steps at a time. `../layers.cpp`, `on_card()`: the products of a layer. `../weight_store.cpp`, `fill_card()`: what lies there: the head, then layer after layer, whole ones only. The RAM they took goes to the experts.

Room for two conversations is set aside before the matrices are placed. Models other than Qwen4 only have their products made there.

The numbers are those of `kernels_scalar.cpp`, for Qwen4 with the functions of `card_math.h` (`MK_ISA=card` is exactly that on the processor), down to the last bit, on every card that rounds as Vulkan demands: integers, single additions and products in a fixed order, nothing fused.
So neither the number of tokens in a pass nor the share of the card changes anything that these kernels would not. Only numbers below 1e-38 may count as zero on one card and not on another. `tests/tiny/on_card.py` checks that with every kind of model.

Without a card all this runs on Mesa's software driver (`apt install mesa-vulkan-drivers`, `--gpu on --gpu-card 0`), which says nothing about speed. A second driver finds other faults: SwiftShader comes with Chromium (`VK_DRIVER_FILES=.../vk_swiftshader_icd.json`).
