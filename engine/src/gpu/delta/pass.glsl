// What both programs of a pass know. Rows are tokens counted from the first one of the oldest group that the matrices lack: `lead` of
// them are older than the pass, `n` are new. A state: S [head][column][row], D [head][group & 1][column][token], K [key head][group & 1][token][dim],
// E [head][group & 1][token]. For this pass alone: rows K [key head][row][dim] and E [head][row], C [key head][new token][earlier token][with key, with query].
layout(local_size_x = 64) in;
layout(std430, binding = 0) buffer State { float s[]; };
layout(std430, binding = 1) buffer Work { float b[]; };
layout(std430, binding = 1) readonly buffer Sign { uint stop; };  // its first word: as a float the number of a stage is so small that a card may take it for 0
layout(push_constant) uniform Pass {
    uint lead, n, odd, heads, key_heads, d;  // odd: the parity of the oldest group
    uint S, D, K, E;                         // in s
    uint k, q, v, step_v, beta, decay, to;   // in b
    uint rows_k, rows_e, c, part;
} p;
const uint GROUP = 16;
uint slot(uint row) { return ((row / GROUP + p.odd) & 1) * GROUP + row % GROUP; }
bool stopped() { return stop != 0; }  // as in float.glsl
