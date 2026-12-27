// What the programs of the picture encoder share. What they work on lies in the room for vectors; weights, or keys and values, are in an
// arena, so that a card that can only look at 128 MB of a buffer is enough. Places count words and are multiples of 4.
// Unlike the language model's programs these may round as the card likes to: the results differ from the processor's in their last bits.
layout(std430, binding = 0) buffer Arena { float g[]; };
layout(std430, binding = 0) buffer ArenaFours { vec4 e[]; };
layout(std430, binding = 1) buffer Room { uint b[]; };
layout(std430, binding = 1) buffer Fours { vec4 f[]; };
#include "float.glsl"
