// The tokens that a token of the pass looks at: `count` from `first` on, the latest `reach` of those up to itself. Token i lies at i % ring.
struct Seen { uint first, count; };
Seen seen(uint pos, uint reach) { const uint end = pos + 1, first = end > reach ? end - reach : 0; return Seen(first, end - first); }
vec2 halves(uint u) { return vec2(half_float(u & 0xffffu), half_float(u >> 16)); }
