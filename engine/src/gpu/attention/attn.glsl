// What the attention programs share: the places of gpu_attention.cpp in a layer's room, w[at + ..], and in the room for vectors, b[]. Both count words.
layout(constant_id = 0) const uint HEADS = 16;
layout(constant_id = 1) const uint IX_HEADS = 8;
layout(constant_id = 2) const uint TOP = 512;
layout(constant_id = 3) const uint SLOTS = 1024;
layout(constant_id = 4) const uint LAYERS = 1;
layout(constant_id = 5) const uint PICTURES = 0;
layout(constant_id = 6) const uint BASE = 1;
layout(constant_id = 7) const uint EPS = 0;
layout(constant_id = 8) const uint MODE = 0;
layout(constant_id = 10) const uint STEP = 1;
layout(std430, binding = 0) buffer Card { uint w[]; };
layout(std430, binding = 1) buffer Work { uint b[]; };
layout(push_constant) uniform Push { uint at, P, n, layer, high, stage, x, y, z; } p;  // where the layer lies; tokens before these, and how many these are; slots ever used
const uint N = 16, RAW = 64, BINS = 2048, MOST = TOP * 4 + 4;
// STEP layers share a room, so that what a conversation uses of it lies together: the angles, once; raw keys and norms of each layer; then for 1024 slots after the other a table of each layer; then in the same way 16 blocks of each
// A table: index keys in groups of 16, their scales; by slot: rank, by rank: slot, by slot: place of the block; by token: its time, and its row and column in a picture
const uint HIGH = 1024 * 64, RAWS = HIGH + 2048 * 64, OWNS = RAW * 128 + 768, TABLES = RAWS + STEP * OWNS, TABLE = 1024 * (36 + PICTURES * 8), BLOCKS = TABLES + SLOTS / 1024 * STEP * TABLE, SCALE = 32, RANK = 33, SLOT = 34, PLACE = 35;
#define LANE (p.layer % STEP)
#define RAW_KEYS (RAWS + LANE * OWNS)
#define KN (RAW_KEYS + RAW * 128)
#define QN (KN + 256)
#define IXQN (KN + 512)
#define IXKN (KN + 640)
// The room for vectors. Of the choice, for each token: a histogram, the limit and how many may equal it, two bits for each rank, and how many are set in 1024 ranks.
const uint OWN = BASE + 192, LISTS = OWN + LAYERS * 64, RECORDS = LISTS + LAYERS * N * TOP, QUERY = RECORDS + LAYERS * 4 * 33;
const uint GATE = QUERY + N * HEADS * 256, IXQ = GATE + N * HEADS * 256, IXS = IXQ + N * IX_HEADS * 32, WEIGHTS = IXS + N * IX_HEADS, CHOICE = WEIGHTS + N * HEADS * MOST;
const uint LIMIT = BINS, BITS = BINS + 2, SETS = BITS + SLOTS / 16, CHOICES = SETS + SLOTS / 512, KEYS = CHOICE + N * CHOICES;
#include "float.glsl"

float on_card(uint i) { return uintBitsToFloat(w[p.at + i]); }
uint table_of(uint slot) { return p.at + TABLES + (slot / 1024 * STEP + LANE) * TABLE; }
uint in_table(uint what, uint slot) { return table_of(slot) + what * 1024 + slot % 1024; }
uint block_at(uint place) { return p.at + BLOCKS + ((place / 16 * STEP + LANE) * 16 + place % 16) * 1032; }  // 4096 bytes, then 16 half floats
float scale_of(uint block, uint i) { return half_float(bitfieldExtract(w[block + 1024 + i / 2], int(i & 1) * 16, 16)); }
// Block i of those token t looks at: x: where it lies, y: its rank, z: how many of its tokens are seen.
uvec3 seen(uint t, uint i) {
    const uint end = p.P + t + 1, m = min(end / 4, TOP); if (i > m) return uvec3(0);
    const uint rows = i < m ? 4 : end & 3; if (rows == 0) return uvec3(0);
    const uint slot = i < m ? b[LISTS + (p.layer * N + t) * TOP + i] : w[in_table(SLOT, end / 4)]; return uvec3(block_at(w[in_table(PLACE, slot)]), w[in_table(RANK, slot)], rows);
}
vec2 turned(vec2 v, vec2 cs) { precise const float a = v.x * cs.x, b = v.y * cs.y, c = v.y * cs.x, d = v.x * cs.y; precise const vec2 r = vec2(a - b, c + d); return r; }
vec2 angle(uint count, uint k) {  // cosine and sine of pair k; in pictures time, row and column take turns
    uint at = count; if (PICTURES != 0) { const uint in_picture = table_of(count / 4) + 36 * 1024 + count % 4096 * 2, more = w[in_picture + 1]; at = w[in_picture] + (k % 3 == 0 ? 0 : k % 3 == 1 ? more & 0xffffu : more >> 16); }
    const uint h = HIGH + (at >> 10) * 64 + k, l = (at & 1023) * 64 + k; return turned(vec2(on_card(h), on_card(h + 32)), vec2(on_card(l), on_card(l + 32)));
}
