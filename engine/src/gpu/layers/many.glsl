// Queries that look at the same head of the attention memory, of tokens next to each other, share the reading of it. Each has the sums it would have alone.
layout(constant_id = 0) const uint HEADS = 1;   // so many of one token
layout(constant_id = 1) const uint TOKENS = 1;  // and so many tokens
const uint M = HEADS * TOKENS;
struct Many { uint first, end, count, token, head; };  // what they see together; how many there are, the last tokens may be fewer; the first one's token and head
Many many(uint group, uint heads, uint n, uint P, uint reach) {
    const uint each = heads / HEADS, t = group / each * TOKENS, last = min(t + TOKENS, n); return Many(seen(P + t, reach).first, P + last, (last - t) * HEADS, t, group % each * HEADS);
}
uint row_of(Many g, uint m, uint heads) { return (g.token + m / HEADS) * heads + g.head + m % HEADS; }
