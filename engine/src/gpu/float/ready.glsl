// What a product reads, made in the work group that made the floats: part k of a record for nc inputs at the word `to`. What stays below 3e-36
// in a whole part counts as zero, since cards may do so.
void ready(uint to, uint nc, uint k, float x[32]) {
    float top = 0.0f; for (uint i = 0; i < 32; i++) top = max(top, abs(x[i]));
    if (top < 3e-36f) for (uint i = 0; i < 32; i++) x[i] = 0.0f;
    put_part(to, nc, k, x);
}
uint record(uint nc) { return nc / 32 * 11; }  // words
